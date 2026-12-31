#include "online/net/udp.h"

#include "match/match.h"

namespace rerun::online {
namespace {
constexpr uint64_t kDirectSilence = 2500;  // both sides send at least a ping a second
constexpr uint64_t kProbeAgain = 5000;     // after a direct path was lost
constexpr uint64_t kKeepRelay = 20000;     // the server closes a pair after a minute without a packet
}  // namespace

Udp::Udp(Peer id, platform::Address bindAddress) : Endpoint(id), game(bindAddress) {}

bool Udp::add(Peer id, platform::Address address, std::unique_ptr<net::Relay> keys) {
    if (!keys || keys->token().empty() || !address.unicast() || id == self() ||
        routes.contains(id) || routes.size() >= match::kMaxPlayers - 1) return false;
    for (auto& [_, route] : routes)
        if (route.keys->token() == keys->token()) return false;
    routes.emplace(id, Route{address, std::move(keys)});
    connect(id);
    return true;
}

void Udp::probe(Peer id, platform::Address candidate, uint64_t nowMs) {
    if (!candidate.unicast() || !routes.contains(id)) return;
    auto& route = routes.at(id);
    route.candidate = candidate;
    route.nextProbe = nowMs;
    route.stopProbing = nowMs + 5000;
    route.lost = false;
}

bool Udp::direct(Peer id) const {
    auto it = routes.find(id);
    return it != routes.end() && it->second.direct;
}

void Udp::remove(Peer id) {
    disconnect(id);
    routes.erase(id);
}

void Udp::emit(Peer to, std::string_view packet) {
    auto& route = routes.at(to);
    // The relay header already authenticates the 64-bit session number.
    static_assert(kDatagram + 9 + 1 + 57 <= net::kMaxPacket);
    std::string payload(1, char(kProtocol));
    payload.append(packet);
    game.send(route.direct ? route.candidate : route.address, route.keys->seal(payload));
}

void Udp::poll(uint64_t nowMs, const Control& control) {
    setTime(nowMs);
    // A continuously readable socket must not monopolise the caller.
    for (unsigned i = 0; i < 512; ++i) {
        auto datagram = game.read();
        if (!datagram) break;
        const std::string_view frame = datagram->bytes;
        if (frame.size() < 8 || !frame.starts_with(net::kNatMagic) || frame[7] != 0x44) {
            if (control && frame.size() <= 2048) control(*datagram);
            continue;
        }
        if (frame.size() < 57 || frame.size() > net::kMaxPacket) continue;
        for (auto& [id, route] : routes) {
            if (route.keys->token() != frame.substr(8, 8)) continue;
            const bool viaServer = route.address == datagram->from;
            if (!viaServer && (!route.candidate.unicast() || route.candidate.ip != datagram->from.ip)) continue;
            auto plain = route.keys->open(frame);
            if (!plain || plain->size() < 2 || uint8_t(plain->front()) != kProtocol) break;
            // A NAT may translate the peer's port differently for direct traffic.
            if (!viaServer && (*plain)[1] == '?') {
                game.send(datagram->from, route.keys->seal(std::string{char(kProtocol), '!'}));
            } else if (!viaServer && (*plain)[1] == '!') {
                route.candidate = datagram->from;
                if (!route.direct) route.relayed = nowMs;
                route.direct = true;
                route.heard = nowMs;
            } else if (viaServer || datagram->from == route.candidate) {
                if (!viaServer) route.heard = nowMs;
                ingest(id, std::string_view(*plain).substr(1));
            }
            break;
        }
    }
    for (auto& [_, route] : routes) {
        const std::string question{char(kProtocol), '?'};
        if (route.direct && nowMs - route.heard >= kDirectSilence) {
            route.direct = false;
            route.lost = true;
            route.nextProbe = nowMs;
        } else if (route.direct && nowMs - route.relayed >= kKeepRelay) {
            // Over the server a question has no answer and no other effect
            game.send(route.address, route.keys->seal(question));
            route.relayed = nowMs;
        }
        if (!route.direct && nowMs >= route.nextProbe && (route.lost || nowMs < route.stopProbing)) {
            game.send(route.candidate, route.keys->seal(question));
            route.nextProbe = nowMs + (route.lost ? kProbeAgain : 250);
        }
    }
    tick(nowMs);
}

}  // namespace rerun::online
