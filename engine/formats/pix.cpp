#include "formats/pix.h"

#include "io/file.h"
#include "io/inflate.h"

namespace rerun {
namespace {

constexpr size_t kSector = 0x800;

}  // namespace

PixArchive PixArchive::open(const std::filesystem::path& path) { return parse(readFile(path)); }

PixArchive PixArchive::parse(Bytes file) {
    PixArchive out;
    ByteReader sizes(file);
    uint32_t packed = sizes.u32();
    uint32_t unpacked = sizes.u32();
    size_t at = kSector;
    while (packed) {
        ByteReader stream(file, at);
        out.blocks_.push_back(inflate(stream.bytes(packed), unpacked));

        ByteReader in(out.blocks_.back());
        const uint32_t count = in.count(6);
        for (uint32_t i = 0; i < count; i++) {
            PixFile entry;
            entry.size = in.u32();
            entry.name = in.zstring();
            entry.block = static_cast<uint32_t>(out.blocks_.size() - 1);
            entry.offset = static_cast<uint32_t>(in.at());
            in.bytes(entry.size);
            out.files_.push_back(std::move(entry));
        }
        if (in.left()) throw FormatError("pix block has bytes left");

        // The sizes of the next block follow the packed bytes directly, the block itself starts on a sector
        at = stream.at() + 8;
        packed = stream.u32();
        unpacked = stream.u32();
        at = (at + kSector - 1) / kSector * kSector;
    }
    return out;
}

PixArchive PixArchive::of(std::vector<std::pair<std::string, std::vector<uint8_t>>> files) {
    PixArchive out;
    for (auto& [name, data] : files) {
        out.files_.push_back({std::move(name), static_cast<uint32_t>(out.blocks_.size()), 0, static_cast<uint32_t>(data.size())});
        out.blocks_.push_back(std::move(data));
    }
    return out;
}

}  // namespace rerun
