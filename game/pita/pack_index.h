#pragma once
// Pack directory. The retail Xbox, prototype, PS2 and HD share this layout even
// where the classes that describe the following field data differ.
#include "io/byte_reader.h"

namespace rerun::pita {

struct PackHeader {
    uint8_t version, flags;
    uint32_t objects, classes;
};

inline PackHeader readPackHeader(ByteReader& in) {
    const auto version = in.u8();
    if (version != 1) throw FormatError("pack of version " + std::to_string(version));
    in.bytes(16);  // name of the tool's run
    const auto flags = in.u8();
    in.bytes(2);
    return {version, flags, in.count(2), in.u32()};
}

enum class Storage : uint16_t { Empty = 0, ByClass = 1, External = 2, Behaviour = 3 };

struct PackEntry {
    Storage storage;
    uint16_t id;
    std::string name;
};

inline PackEntry readPackEntry(ByteReader& in) {
    const uint16_t word = in.u16();
    PackEntry entry{static_cast<Storage>(word >> 12), static_cast<uint16_t>(word & 0xfff)};
    if (entry.storage > Storage::Behaviour) throw FormatError("pack with an object stored in an unknown way");
    if (entry.storage == Storage::External || entry.storage == Storage::Behaviour) entry.name = in.zstring();
    return entry;
}

}  // namespace rerun::pita
