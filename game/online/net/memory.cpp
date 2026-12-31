#include "online/net/memory.h"

#include <algorithm>
#include <map>
#include <random>
#include <stdexcept>

#include "match/match.h"
#include "online/net/endpoint.h"

namespace rerun::online {

struct MemoryNetwork::Impl {
    struct Port final : net::Endpoint {
        Port(Impl& network, Peer id) : Endpoint(id), wire(network) {}
        Impl& wire;
        void emit(Peer to, std::string_view packet) override {
            wire.post(self(), to, packet);
        }
    };
    struct Flight {
        Peer from, to;
        std::string bytes;
    };

    Conditions path;
    std::mt19937 random;
    uint64_t now = 0;
    std::vector<std::unique_ptr<Port>> ports;
    std::multimap<uint64_t, Flight> flights;  // insertion order breaks ties

    bool chance(uint32_t perThousand) { return random() % 1000 < perThousand; }

    void post(Peer from, Peer to, std::string_view packet) {
        if (chance(path.loss)) return;
        const int copies = chance(path.duplicate) ? 2 : 1;
        for (int i = 0; i < copies; ++i) {
            uint64_t delay = path.delayMs + random() % (uint64_t(path.jitterMs) + 1);
            if (chance(path.reorder)) delay += uint64_t(path.delayMs) + path.jitterMs + 1;
            flights.emplace(now + delay, Flight{from, to, std::string(packet)});
        }
    }

    void deliver(uint64_t until) {
        while (!flights.empty() && flights.begin()->first <= until) {
            auto item = flights.extract(flights.begin());
            now = item.key();
            auto& flight = item.mapped();
            auto& port = *ports[flight.to];
            port.setTime(now);
            port.ingest(flight.from, flight.bytes);
        }
        now = until;
    }
};

MemoryNetwork::MemoryNetwork(size_t count, Conditions conditions, uint32_t seed) : impl(std::make_unique<Impl>()) {
    if (!count || count > match::kMaxPlayers) throw std::invalid_argument("network size");
    impl->path = conditions;
    impl->random.seed(seed);
    for (Peer i = 0; i < count; ++i) {
        auto& port = impl->ports.emplace_back(std::make_unique<Impl::Port>(*impl, i));
        for (Peer j = 0; j < count; ++j) port->connect(j);
    }
}

MemoryNetwork::~MemoryNetwork() = default;
Link& MemoryNetwork::link(Peer peer) { return *impl->ports.at(peer); }
void MemoryNetwork::conditions(Conditions value) { impl->path = value; }

void MemoryNetwork::advance(uint32_t elapsedMs) {
    const auto end = impl->now + elapsedMs;
    // Service timers every ten milliseconds, independent of the caller's frame rate.
    for (auto next = impl->now / 10 * 10 + 10; next <= end; next += 10) {
        impl->deliver(next);
        for (auto& port : impl->ports) port->tick(next);
    }
    impl->deliver(end);
    for (auto& port : impl->ports) port->setTime(end);
}

void MemoryNetwork::disconnect(Peer peer) {
    auto& port = *impl->ports.at(peer);
    for (auto& other : impl->ports) {
        port.disconnect(other->self());
        other->disconnect(peer);
    }
    std::erase_if(impl->flights, [peer](const auto& item) {
        return item.second.from == peer || item.second.to == peer;
    });
}

}  // namespace rerun::online
