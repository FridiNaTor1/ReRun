#pragma once

#include <deque>
#include <map>
#include <string>
#include <string_view>

#include "online/net/link.h"

namespace rerun::online::net {

// Both transports pass complete datagrams here, after authentication for UDP.
class Endpoint : public Link {
public:
    explicit Endpoint(Peer id) : local(id) {}
    Peer self() const override { return local; }
    bool send(Peer to, std::span<const uint8_t> bytes, bool reliable) override;
    std::optional<Message> receive() override;
    State state(Peer peer) const override;
    uint32_t rttMs(Peer peer) const override;

    // One a second to each machine; lost: without an answer until the next one
    struct Pings { uint32_t asked = 0, lost = 0; };
    Pings pings(Peer peer) const;

    void connect(Peer peer);
    void disconnect(Peer peer);
    void ingest(Peer from, std::string_view packet);
    void setTime(uint64_t nowMs) { if (nowMs > now) now = nowMs; }
    void tick(uint64_t nowMs);

private:
    virtual void emit(Peer to, std::string_view packet) = 0;
    struct Transfer {
        std::vector<uint8_t> bytes;
        uint64_t missing;
        uint64_t retryAt = 0;
    };
    struct Connection {
        State state = State::Connected;
        uint64_t seen = 0, ping = 0;
        uint32_t rtt = 0, sending = 0, expecting = 0;
        Pings pings;
        bool asks = false;  // the last ping has no answer yet
        std::map<uint32_t, Transfer> outgoing, incoming;
    };
    Peer local;
    uint64_t now = 0;
    std::map<Peer, Connection> peers;
    std::deque<Message> inbox;

    void transmit(Peer to, uint32_t id, Transfer& message, uint32_t rtt);
    void flush(Peer from, Connection& peer);
};

}  // namespace rerun::online::net
