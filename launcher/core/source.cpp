#include "source_internal.h"
#include "install.h"

#include <array>
#include <fstream>
#include <set>

#include "gamecube.h"
#include "io/byte_reader.h"
#include "io/file.h"
#include "io/text.h"
#include "platform/sha256.h"

namespace fs = std::filesystem;

namespace rerun::install {

std::string_view versionId(Version version) {
    switch (version) {
    case Version::XboxUsa: return "xbox-usa";
    case Version::XboxEur: return "xbox-eur";
    case Version::Ps2Eur: return "ps2-eur";
    case Version::Ps3Usa: return "ps3-usa";
    case Version::Ps3Eur: return "ps3-eur";
    case Version::CubeUsa: return "gc-usa";
    case Version::CubeEur: return "gc-eur";
    default: return "unknown";
    }
}

namespace detail {
namespace {

#include "xbox.inc"
#include "ps2.inc"
#include "gamecube.inc"

constexpr File kHdUsa{"CELDAMAGE.DPK", 581627994, "26fc6ff2aa0f3c3e9295a426b282365f6c2b9b809141e317b44b1cd395a69c0e"};
constexpr File kHdEur{"CELDAMAGE.DPK", 581628506, "ad4888cbe1984476f1ff8ce10feda54fb4bded90639b9a576ec69f6c81f0294e"};

// Android document providers supply a descriptor path with no extension. The two
// archives have distinct sizes. Check the whole digest as we copy, in bounded chunks.
Source hdArchive(const fs::path& path, Index& index) {
    const auto size = fs::file_size(path);
    char magic[4]{};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {Status::IoError};
    if (!in.read(magic, sizeof magic) || std::string_view(magic, sizeof magic) != "DPKB") return {};
    if (size != kHdUsa.size && size != kHdEur.size) return {.status = Status::BadData, .file = std::string(kHdUsa.name)};
    index.emplace(lowerText(kHdUsa.name), Location{path, 0, size});
    return {Status::Ok, size == kHdUsa.size ? Version::Ps3Usa : Version::Ps3Eur, size};
}

// What people have their discs in, and we do not look into
bool packed(const fs::path& path) {
    char start[8]{};
    std::ifstream(path, std::ios::binary).read(start, sizeof start);
    const std::string_view all(start, sizeof start);
    for (const std::string_view magic : {"PK\3\4", "7z\xbc\xaf", "Rar!", "MComprHD", "CISO", "ZISO", "\x1f\x8b", "\xfd" "7zXZ", "\x7fPKG", "\x28\xb5\x2f\xfd"})
        if (all.starts_with(magic)) return true;
    return false;
}

// The later versions of Cel Damage HD for PlayStation 4 and Switch, as people have them
bool notOurs(const fs::path& path) {
    char start[4]{};
    std::ifstream(path, std::ios::binary).read(start, sizeof start);
    const std::string_view all(start, sizeof start);
    return all == "\x7f" "CNT" || all == "PFS0";
}

// XDVDFS directory tree, after FSWLauncher engine/platform/xdvdfs.cpp.
// Disc names are only lookup keys. Only names from our manifest become output paths.
class XboxImage {
public:
    XboxImage(const fs::path& path, Index& files)
        : path_(path), files_(files), size_(fs::file_size(path)), in_(path, std::ios::binary) {}

    Image open() {
        if (!in_) throw std::ios_base::failure("cannot open image");
        for (uint64_t base : {0u, 0x18300000u, 0x2080000u, 0xfd90000u}) {
            if (size_ < base + 33 * kSector) continue;
            std::array<char, kSector> header;
            in_.seekg(base + 32 * kSector);
            if (!in_.read(header.data(), header.size())) throw std::ios_base::failure("cannot read volume");
            const std::string_view block(header.data(), header.size());
            constexpr auto magic = "MICROSOFT*XBOX*MEDIA";
            if (!block.starts_with(magic) || !block.ends_with(magic)) continue;
            base_ = base;
            const auto* root = reinterpret_cast<const uint8_t*>(header.data() + 20);
            return directory(le32(root), le32(root + 4), "", 0) ? Image::Whole : Image::Broken;
        }
        return Image::None;
    }

private:
    bool directory(uint32_t sector, uint32_t size, const std::string& prefix, unsigned depth) {
        const uint64_t offset = base_ + sector * kSector;
        if (depth > 16 || offset + size > size_ || size > budget_ || !visited_.insert(sector).second) return false;
        budget_ -= size;
        std::vector<uint8_t> data(size);
        in_.seekg(offset);
        if (!in_.read(reinterpret_cast<char*>(data.data()), size)) return false;
        std::set<uint32_t> seen;
        std::vector<uint32_t> pending{0};
        while (!pending.empty()) {
            const auto at = pending.back();
            pending.pop_back();
            if (at + 14 > size || !seen.insert(at).second) return false;
            const auto* p = data.data() + at;
            for (auto child : {le16(p), le16(p + 2)})
                if (child) pending.push_back(child * 4);
            if (!p[13] || at + 14 + p[13] > size) return false;
            const std::string_view name(reinterpret_cast<const char*>(p + 14), p[13]);
            if (name == "." || name == ".." || name.find_first_of("/\\:\0", 0, 4) != name.npos) return false;
            const auto key = prefix + lowerText(name);
            const auto start = le32(p + 4), count = le32(p + 8);
            const uint64_t pos = base_ + start * kSector;
            if (pos + count > size_ || key.size() > 1024 || files_.size() >= 4096) return false;
            if (p[12] & 16) {
                if (count && !directory(start, count, key + "/", depth + 1)) return false;
            } else if (!files_.emplace(key, Location{path_, pos, count}).second) return false;
        }
        return true;
    }

    static constexpr uint64_t kSector = 2048;
    const fs::path& path_;
    Index& files_;
    uint64_t size_, base_ = 0;
    std::ifstream in_;
    std::set<uint32_t> visited_;
    uint32_t budget_ = 4 << 20;  // bound memory on malformed images
};

// A folder with the program of some disc in it, or what tells the console its name
bool aDisc(const fs::path& path) { return !findOnDisc(path, "default.xbe").empty() || !findOnDisc(path, "SYSTEM.CNF").empty() || !findOnDisc(path, "sys/main.dol").empty(); }

void folder(const fs::path& path, Index& index) {
    const auto there = [&](std::string_view name) { return !findOnDisc(path, name).empty(); };
    const auto kind = there(kCubeUsa[0].name) ? Version::CubeUsa : there(kPs2Eur[0].name) ? Version::Ps2Eur : Version::XboxUsa;
    // Emulators put a GameCube's files into a folder beside its program
    const fs::path files = kind == Version::CubeUsa ? findOnDisc(path, "files") : fs::path();
    for (const File& file : manifest(kind)) {
        auto found = findOnDisc(path, file.name);
        if (found.empty() && !files.empty()) found = findOnDisc(files, file.name);
        if (!found.empty() && fs::is_regular_file(found))
            index.emplace(lowerText(file.name), Location{found, 0, fs::file_size(found)});
    }
}

}  // namespace

std::vector<File> manifest(Version version) {
    std::vector<File> out;
    switch (version) {
    case Version::Ps3Usa: return {kHdUsa};
    case Version::Ps3Eur: return {kHdEur};
    case Version::Ps2Eur: return {std::begin(kPs2Eur), std::end(kPs2Eur)};
    case Version::CubeUsa: case Version::CubeEur:
        if (version == Version::CubeUsa) out.assign(std::begin(kCubeUsa), std::end(kCubeUsa));
        else out.assign(std::begin(kCubeEur), std::end(kCubeEur));
        out.insert(out.end(), std::begin(kCubeCommon), std::end(kCubeCommon));
        return out;
    case Version::XboxUsa: out.assign(std::begin(kUsa), std::end(kUsa)); break;
    case Version::XboxEur: out.assign(std::begin(kEur), std::end(kEur)); break;
    default: return {};
    }
    out.insert(out.end(), std::begin(kCommon), std::end(kCommon));
    return out;
}

Source inspect(const fs::path& source, Index& index) {
    try {
        if (fs::is_directory(source)) {
            auto hd = findOnDisc(source, "USRDIR/CELDAMAGE.DPK");
            if (hd.empty()) hd = findOnDisc(source, kHdUsa.name);
            if (!hd.empty() && fs::is_regular_file(hd)) return hdArchive(hd, index);
            folder(source, index);
        } else {
            if (!fs::is_regular_file(source)) return {Status::IoError};
            if (auto hd = hdArchive(source, index); hd.status != Status::Unsupported) return hd;
            auto image = cubeImage(source, index);
            if (image == Image::Packed || (image == Image::None && packed(source))) return {Status::Packed};
            if (notOurs(source)) return {Status::OtherGame};
            std::string missing;
            if (image == Image::None) image = XboxImage(source, index).open();
            if (image == Image::None) image = ps2Image(source, index, missing);
            if (!missing.empty()) return {.status = Status::Incomplete, .file = missing};
            if (image == Image::None) return {};
            if (image != Image::Whole) return {image == Image::Broken ? Status::CutShort : Status::OtherGame};
        }

        Version version = Version::Unknown;
        std::string damaged;
        for (const auto candidate : {Version::XboxUsa, Version::XboxEur, Version::Ps2Eur, Version::CubeUsa, Version::CubeEur}) {
            const File program = manifest(candidate).front();
            const auto it = index.find(lowerText(program.name));
            if (it == index.end() || it->second.size != program.size) continue;
            Reader in(it->second);
            std::vector<char> bytes(program.size);
            if (!in.read(bytes)) {
                if (in.failed()) return {Status::IoError};
                bytes.clear();  // a sector that says nothing sensible
            }
            if (sha256Hex(bytes.data(), bytes.size()) == program.hash) {
                version = candidate;
                break;
            }
            damaged = program.name;
        }
        if (!damaged.empty() && version == Version::Unknown) return {.status = Status::BadData, .file = damaged};
        if (version == Version::Unknown) return {fs::is_directory(source) && !aDisc(source) ? Status::Unsupported : Status::OtherGame};

        Source result{Status::Ok, version};
        for (const File& file : manifest(version)) {
            result.bytes += file.size;
            const auto it = index.find(lowerText(file.name));
            if (result.file.empty() && (it == index.end() || it->second.size != file.size)) {
                result.status = Status::Incomplete;
                result.file = file.name;
            }
        }
        return result;
    } catch (const FormatError&) {
        return {Status::IoError};
    } catch (const std::system_error&) {
        return {Status::IoError};
    }
}

}  // namespace detail

Source identify(const fs::path& source) {
    detail::Index index;
    return detail::inspect(source, index);
}

}  // namespace rerun::install
