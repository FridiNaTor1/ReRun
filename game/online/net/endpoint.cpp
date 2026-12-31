#include "online/net/endpoint.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <utility>

namespace rerun::online::net {
namespace {

enum Kind : char { Data = 1, Part, Ack, Ping, Pong };
constexpr size_t kWindow = 8;  // at most this many unconsumed reliable messages per direction per peer
constexpr size_t kInbox = 256;
constexpr uint64_t kTimeout = 10000;
constexpr uint64_t kProbe = 1000;

uint64_t parts(size_t size) {
    static_assert(Link::kReliable < 63 * Link::kDatagram);
    const auto count = std::max<size_t>(1, (size + Link::kDatagram - 1) / Link::kDatagram);
    return (uint64_t{1} << count) - 1;
}

std::string header(Kind kind, uint32_t id) {
    return {kind, char(id >> 24), char(id >> 16), char(id >> 8), char(id)};
}

uint32_t number(std::string_view packet) {
    uint32_t value = 0;
    for (size_t i = 1; i <= 4; ++i) value = value << 8 | uint8_t(packet[i]);
    return value;
}

}  // namespace

State Endpoint::state(Peer peer) const {
    auto it = peers.find(peer);
    return it == peers.end() ? State::Disconnected : it->second.state;
}

uint32_t Endpoint::rttMs(Peer peer) const {
    auto it = peers.find(peer);
    return it == peers.end() ? 0 : it->second.rtt;
}

Endpoint::Pings Endpoint::pings(Peer peer) const {
    auto it = peers.find(peer);
    return it == peers.end() ? Pings{} : it->second.pings;
}

void Endpoint::connect(Peer peer) {
    if (peer == local) return;
    disconnect(peer);
    peers[peer].seen = now;
    peers[peer].ping = now;
}

void Endpoint::disconnect(Peer peer) {
    peers.erase(peer);
    std::erase_if(inbox, [peer](const Message& message) { return message.from == peer; });
}

bool Endpoint::send(Peer to, std::span<const uint8_t> bytes, bool reliable) {
    if (state(to) != State::Connected || bytes.size() > (reliable ? kReliable : kDatagram)) return false;
    if (!reliable) {
        std::string packet(1, Data);
        if (!bytes.empty()) packet.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        emit(to, packet);
        return true;
    }

    auto& peer = peers.at(to);
    // No sequence reuse within a session. A missing first message must hold the window open.
    if (peer.sending == std::numeric_limits<uint32_t>::max() ||
        (!peer.outgoing.empty() && peer.sending - peer.outgoing.begin()->first >= kWindow)) return false;
    const auto id = peer.sending++;
    auto& message = peer.outgoing[id];
    message.bytes.assign(bytes.begin(), bytes.end());
    message.missing = parts(bytes.size());
    transmit(to, id, message, peer.rtt);
    return true;
}

void Endpoint::transmit(Peer to, uint32_t id, Transfer& message, uint32_t rtt) {
    auto packet = header(Part, id);
    // Size minus one would exclude empty messages. Use three bytes for 0..65536.
    const auto size = message.bytes.size();
    packet += char(size >> 16);
    packet += char(size >> 8);
    packet += char(size);
    for (auto mask = message.missing; mask; mask &= mask - 1) {
        const auto index = std::countr_zero(mask);
        const size_t start = index * kDatagram;
        packet.resize(8);
        packet += char(index);
        if (size) packet.append(reinterpret_cast<const char*>(message.bytes.data() + start), std::min(size - start, kDatagram));
        emit(to, packet);
    }
    message.retryAt = now + (rtt ? std::max(80u, rtt * 2) : 250u);
}

void Endpoint::flush(Peer from, Connection& peer) {
    while (inbox.size() < kInbox) {
        auto it = peer.incoming.find(peer.expecting);
        if (it == peer.incoming.end() || it->second.missing) break;
        inbox.push_back({from, std::move(it->second.bytes), true});
        peer.incoming.erase(it);
        ++peer.expecting;
    }
}

std::optional<Message> Endpoint::receive() {
    if (inbox.empty()) return {};
    auto message = std::move(inbox.front());
    inbox.pop_front();
    if (inbox.size() == kInbox - 1) {
        for (auto& [from, peer] : peers) {
            flush(from, peer);
            if (inbox.size() == kInbox) break;
        }
    }
    return message;
}

void Endpoint::ingest(Peer from, std::string_view packet) {
    if (state(from) != State::Connected || packet.empty() || packet.size() > kDatagram + 9) return;
    auto& peer = peers.at(from);
    if (packet[0] == Data) {
        if (packet.size() > kDatagram + 1) return;
        if (inbox.size() < kInbox) inbox.push_back({from, {packet.begin() + 1, packet.end()}, false});
    } else if (packet.size() == 5 && packet[0] == Ping) {
        emit(from, header(Pong, number(packet)));
    } else if (packet.size() == 5 && packet[0] == Pong) {
        if (number(packet) != uint32_t(peer.ping) || now - peer.ping > kTimeout) return;
        peer.rtt = std::max(1u, uint32_t(now - peer.ping));
        peer.asks = false;
    } else if (packet.size() == 6 && packet[0] == Ack) {
        auto it = peer.outgoing.find(number(packet));
        auto index = uint8_t(packet[5]);
        if (it == peer.outgoing.end() || index >= 64) return;
        it->second.missing &= ~(uint64_t{1} << index);
        if (!it->second.missing) peer.outgoing.erase(it);
    } else if (packet.size() >= 9 && packet[0] == Part) {
        const auto id = number(packet);
        const size_t size = size_t(uint8_t(packet[5])) << 16 | size_t(uint8_t(packet[6])) << 8 | uint8_t(packet[7]);
        const auto index = uint8_t(packet[8]);
        const size_t start = index * kDatagram;
        if (size > kReliable || (index && start >= size) || packet.size() - 9 != std::min(kDatagram, size - start) ||
            id == std::numeric_limits<uint32_t>::max() || uint64_t(id) >= uint64_t(peer.expecting) + kWindow) return;
        if (id >= peer.expecting) {
            auto [it, fresh] = peer.incoming.try_emplace(id);
            auto& message = it->second;
            if (fresh) {
                message.bytes.resize(size);
                message.missing = parts(size);
            }
            if (message.bytes.size() != size) return;
            const auto bit = uint64_t{1} << index;
            if (message.missing & bit) {
                std::copy(packet.begin() + 9, packet.end(), message.bytes.begin() + start);
                message.missing &= ~bit;
                flush(from, peer);
            }
        }
        // An acknowledgement may itself have been lost, including after delivery.
        emit(from, header(Ack, id) + char(index));
    } else return;
    peer.seen = now;
}

void Endpoint::tick(uint64_t nowMs) {
    setTime(nowMs);
    for (auto& [id, peer] : peers) {
        if (peer.state != State::Connected) continue;
        if (now - peer.seen >= kTimeout) {
            peer = {};
            peer.state = State::TimedOut;
            continue;
        }
        if (now - peer.ping >= kProbe) {
            peer.ping = now;
            peer.pings.lost += std::exchange(peer.asks, true), ++peer.pings.asked;
            emit(id, header(Ping, uint32_t(now)));
        }
        for (auto& [seq, transfer] : peer.outgoing)
            if (now >= transfer.retryAt) transmit(id, seq, transfer, peer.rtt);
    }
}

}  // namespace rerun::online::net
