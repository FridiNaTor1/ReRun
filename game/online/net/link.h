#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace rerun::online {

// One peer per machine, including machines with several players. The lobby assigns stable numbers.
using Peer = uint32_t;
enum class State { Disconnected, Connected, TimedOut };
struct Message {
    Peer from;
    std::vector<uint8_t> bytes;
    bool reliable;
};

// A single owner pumps the link outside the simulation, even when nobody is sending.
// Reliable messages arrive once, in order per sender while connected. Other messages
// may be dropped, doubled or reordered and never wait for a reliable message.
class Link {
public:
    static constexpr size_t kDatagram = 1100;  // leaves space for transport and relay headers in 1200 bytes
    static constexpr size_t kReliable = 65536;

    virtual ~Link() = default;
    virtual Peer self() const = 0;
    // Copies bytes. False for a bad destination, oversize message or full send queue.
    virtual bool send(Peer to, std::span<const uint8_t> bytes, bool reliable) = 0;
    virtual std::optional<Message> receive() = 0;
    virtual State state(Peer peer) const = 0;
    virtual uint32_t rttMs(Peer peer) const = 0;  // zero until measured
};

}  // namespace rerun::online
