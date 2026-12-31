#pragma once
#include <string>
#include <vector>

#include "io/byte_reader.h"

namespace rerun::online::session::wire {

using Packet = std::vector<uint8_t>;
enum Kind : uint8_t { Ready = 0xb0, Start, Hands, Step, Hash, Reject, History, Setup, Progress, Replay, Objects, Head, Need, Tail, Continue };

constexpr int kMostPoints = 1'000'000;  // of one car, either way

inline void put(Packet& packet, uint64_t number, unsigned count) {
    for (unsigned i = 0; i < count; ++i) packet.push_back(static_cast<uint8_t>(number >> (8 * i)));
}
inline void text(Packet& packet, const std::string& value) {
    put(packet, value.size(), 4);
    packet.insert(packet.end(), value.begin(), value.end());
}
inline std::string text(ByteReader& reader) {
    const auto value = reader.bytes(reader.u32());
    return {value.begin(), value.end()};
}
inline uint64_t number(ByteReader& reader) {
    const uint64_t low = reader.u32();
    return low | (uint64_t(reader.u32()) << 32);
}
inline Packet header(Kind kind, uint64_t revision) {
    Packet packet{kind};
    put(packet, revision, 8);
    return packet;
}

}  // namespace rerun::online::session::wire
