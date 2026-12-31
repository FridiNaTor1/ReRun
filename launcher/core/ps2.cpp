#include "source_internal.h"

#include <algorithm>
#include <array>
#include <set>
#include <sstream>

#include "io/byte_reader.h"
#include "io/file.h"
#include "io/text.h"

namespace fs = std::filesystem;

namespace rerun::install::detail {
namespace {

// The disc has one track, all of it Mode 2 Form 1. So the 2048 bytes of a sector that an ISO keeps are whole,
// and only the rest of the raw sector in a BIN, its address and checksums, is gone.
constexpr uint64_t kSector = 2352, kData = 2048, kStart = 24;

// Only the single data track used by the European disc. A cue may name a sibling, never an arbitrary path.
fs::path track(const fs::path& cue, std::string& missing) {
    if (fs::file_size(cue) > 4096) return {};
    const auto file = readStart(cue, 4096);
    std::istringstream in(std::string(file.begin(), file.end()));
    std::string line, name;
    bool mode = false, start = false;
    while (std::getline(in, line)) {
        std::istringstream row(line);
        std::string op, arg, value;
        if (!(row >> op) || sameText(op, "rem")) continue;
        if (sameText(op, "file") && name.empty()) {
            if ((row >> std::ws).get() != '"' || !std::getline(row, name, '"') || !(row >> arg) || !sameText(arg, "binary")) return {};
            if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:\0", 0, 4) != name.npos) return {};
        } else if (sameText(op, "track") && !mode) {
            if (name.empty() || !(row >> arg >> value) || arg != "01" || (!sameText(value, "mode2/2352") && !sameText(value, "mode1/2048"))) return {};
            mode = true;
        } else if (sameText(op, "index") && mode && !start) {
            if (!(row >> arg >> value) || arg != "01" || value != "00:00:00") return {};
            start = true;
        } else return {};
        if (row >> arg) return {};
    }
    if (!start) return {};
    const auto image = findOnDisc(fs::absolute(cue).parent_path(), name);
    if (image.empty()) missing = name;
    return image;
}

class Ps2Image {
public:
    Ps2Image(const fs::path& path, Index& files, bool raw)
        : path_(path), files_(files), raw_(raw), sector_(raw ? kSector : kData), sectors_(fs::file_size(path) / sector_), in_(path, std::ios::binary) {}

    Image open() {
        if (sectors_ <= 16) return Image::None;
        std::array<char, kData> volume;
        in_.seekg(static_cast<std::streamoff>(16 * sector_));
        if (!readChunk(in_, volume, raw_) || std::string_view(volume.data(), 7) != "\1CD001\1") return Image::None;
        const auto* root = reinterpret_cast<const uint8_t*>(volume.data() + 156);
        if (root[0] >= 34 && (root[25] & 2) && directory(le32(root + 2), le32(root + 10), "", 0)) return Image::Whole;
        return strange_ ? Image::Strange : Image::Broken;
    }

private:
    bool directory(uint64_t sector, uint32_t size, const std::string& prefix, unsigned depth) {
        if (depth > 16 || !size || size > budget_ || sector * kData + size > sectors_ * kData ||
            !seen_.insert(sector).second) return false;
        budget_ -= size;
        std::vector<char> bytes(size);
        in_.seekg(static_cast<std::streamoff>(sector * sector_));
        if (!readChunk(in_, bytes, raw_)) return false;
        for (size_t at = 0; at < size;) {
            const auto* p = reinterpret_cast<const uint8_t*>(bytes.data() + at);
            if (!p[0]) {
                at += kData - at % kData;
                continue;
            }
            if (p[0] < 34 || p[0] > size - at || p[0] > kData - at % kData || !p[32] || p[32] + 33 > p[0]) return false;
            at += p[0];
            if (p[32] == 1 && p[33] <= 1) continue;  // self, parent
            std::string_view name(reinterpret_cast<const char*>(p + 33), p[32]);
            if (name.ends_with(";1")) name.remove_suffix(2);
            if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:\0", 0, 4) != name.npos) return false;
            const auto key = prefix + lowerText(name);
            const uint64_t start = le32(p + 2), count = le32(p + 10);
            if (key.size() > 1024 || files_.size() >= 4096 || p[1] || p[26] || p[27] || (p[25] & 128)) return strange_ = true, false;
            if (start * kData + count > sectors_ * kData) return false;
            if (p[25] & 2) {
                if (!directory(start, static_cast<uint32_t>(count), key + "/", depth + 1)) return false;
            } else if (!files_.emplace(key, Location{path_, start * sector_, count, raw_}).second) return false;
        }
        return true;
    }

    const fs::path& path_;
    Index& files_;
    bool raw_, strange_ = false;
    uint64_t sector_, sectors_;
    std::ifstream in_;
    std::set<uint64_t> seen_;
    uint32_t budget_ = 4 << 20;
};

}  // namespace

Image ps2Image(const fs::path& source, Index& index, std::string& missing) {
    const auto path = sameText(source.extension().string(), ".cue") ? track(source, missing) : source;
    if (path.empty() || !fs::is_regular_file(path)) return Image::None;
    for (const bool raw : {true, false})
        if (const auto image = Ps2Image(path, index, raw).open(); image != Image::None) return image;
    return Image::None;
}

// Intermediate chunks end on a logical sector. Only the file's final sector can be short.
bool readChunk(std::ifstream& in, std::span<char> bytes, bool mode2) {
    if (!mode2) return bool(in.read(bytes.data(), static_cast<std::streamsize>(bytes.size())));
    std::array<char, kSector> sector;
    while (!bytes.empty()) {
        if (!in.read(sector.data(), sector.size()) || sector[15] != 2 || (sector[18] & 32)) return false;
        const auto n = std::min(bytes.size(), static_cast<size_t>(kData));
        std::copy_n(sector.data() + kStart, n, bytes.data());
        bytes = bytes.subspan(n);
    }
    return true;
}

}  // namespace rerun::install::detail
