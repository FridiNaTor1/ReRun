#include "online/crowd.h"

#include <algorithm>
#include <array>
#include <string>

#include "online/net/memory.h"
#include "online/service.h"

namespace rerun::online {

struct Crowd::Impl {
    MemoryNetwork wire;
    std::vector<std::unique_ptr<Service>> machines;
    std::map<Peer, std::string> names;
    std::vector<std::string> order;
    size_t shown, late;
    uint64_t last = 0;

    Impl(const Disc& disc, size_t own, size_t others, size_t more) : wire(1 + others + more), shown(1 + others), late(more) {
        constexpr std::array<std::string_view, 12> kNames{"Ada", "Constantin", "Mia", "Bj\u00f8rn", "WWWWWWWWWW", "Jo", "Road Kill", "Liselotte", "Max", "Toon King", "Eve", "smasher99"};
        const std::string content = disc.hasLaterWeapons() ? "ps2" : "xbox";
        lobby::Settings settings{"crowd", content, "crowd", "dw_DS1_Arena"};
        settings.capacity = static_cast<uint8_t>(std::max<size_t>(lobby::kUsualCapacity, own + others + more));
        settings.unique = settings.capacity <= lobby::kUniqueLimit;
        for (size_t i = 0; i < 1 + others + more; i++) {
            std::string name{kNames[i % kNames.size()]};
            if (i >= kNames.size()) name = name.substr(0, 8) + std::to_string(i / kNames.size() + 1);
            const auto peer = static_cast<Peer>(i);
            names[peer] = name, order.push_back(name);
            lobby::Member me{peer, name, {{name}}};
            for (size_t seat = 1; i == 0 && seat < own; seat++) me.seats.push_back({name + " " + std::to_string(seat + 1)});
            machines.push_back(i ? std::make_unique<Service>(wire.link(peer), 0, me, settings) : std::make_unique<Service>(wire.link(peer), me, settings));
        }
        stage(shown);
    }
    void stage(size_t count) {
        std::map<Peer, std::string> there;
        for (size_t i = 1; i < count; i++) there[static_cast<Peer>(i)] = order[i];
        for (auto& machine : machines) machine->staging(there, std::span(order).first(count));
    }
};

Crowd::Crowd(const Disc& disc, size_t own, size_t others, size_t late) : impl_(std::make_unique<Impl>(disc, own, others, late)) {}
Crowd::~Crowd() = default;
Service& Crowd::service() { return *impl_->machines.front(); }

void Crowd::poll(uint64_t now) {
    auto& all = *impl_;
    const auto elapsed = static_cast<uint32_t>(now - all.last);
    if (all.late && all.last < 10000 && now >= 10000) all.stage(all.shown += all.late);
    if (all.late && all.last < 12000 && now >= 12000) {
        // The first of them, so that the last one has a place to fill
        for (size_t i = 0; i < all.late; i++) all.machines.front()->departed(static_cast<Peer>(1 + i));
    }
    all.last = now;
    all.wire.advance(elapsed);
    for (size_t i = 1; i < all.shown; i++) {
        Service& machine = *all.machines[i];
        machine.advance(elapsed);
        const auto& state = machine.state();
        if (state.phase != Phase::Lobby) continue;
        for (const auto& member : state.room.members)
            if (member.peer == state.self && !member.seats.front().character)
                machine.choose(0, static_cast<match::CharacterId>((i * 7 + i / 10 + now / 500) % match::kCharacters.size()), 0, i % 3 && i % 9 != 5);  // some still choose
    }
}

}  // namespace rerun::online
