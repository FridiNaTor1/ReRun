#pragma once

#include <functional>

#include "match/simulation.h"
#include "online/net/endpoint.h"
#include "online/net/relay.h"
#include "platform/datagram.h"

namespace rerun::online {

constexpr uint8_t kProtocol = 21;
// Whoever raises the one has to think of the other: a changed simulation needs both, a changed packet the protocol alone
static_assert(kProtocol == 21 && match::kSimulation == 21, "see match/simulation.h, then write both numbers here");

// Game, reports and negotiation share this socket. The NAT control port is separate.
// poll takes monotonic milliseconds. A control handler may consume non-game packets.
class Udp final : private net::Endpoint {
public:
    using Control = std::function<void(const platform::Datagram&)>;
    explicit Udp(Peer self, platform::Address bindAddress = {});
    Link& link() { return *this; }
    using net::Endpoint::pings;
    platform::DatagramSocket& socket() { return game; }
    bool add(Peer id, platform::Address address, std::unique_ptr<net::Relay> keys);
    // Start on the relay and try a direct path with authenticated probes.
    // When nothing comes over the direct path any more, the relay takes over
    // again and the probes go on.
    void probe(Peer id, platform::Address candidate, uint64_t nowMs);
    bool direct(Peer id) const;
    void remove(Peer id);
    void poll(uint64_t nowMs, const Control& control = {});

private:
    struct Route {
        platform::Address address;
        std::unique_ptr<net::Relay> keys;
        platform::Address candidate;
        uint64_t nextProbe = 0, stopProbing = 0;
        uint64_t heard = 0, relayed = 0;  // last over the direct path, last sent to keep the relay open
        bool direct = false, lost = false;
    };
    platform::DatagramSocket game;
    std::map<Peer, Route> routes;
    void emit(Peer to, std::string_view packet) override;
};

}  // namespace rerun::online
