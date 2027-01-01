#include "online/lobby/lots.h"

#include <algorithm>
#include <random>
#include <tuple>
#include <vector>

#include "online/lobby/lobby.h"
#include "online/lobby/teams.h"

namespace rerun::online::lobby {
namespace {

struct Drawn {
    Seat* seat;
    uint32_t group;
};

// Those who play. Whoever came alone has 0, and several at one machine belong together
std::vector<Drawn> playing(State& room) {
    std::vector<Drawn> out;
    for (size_t i = 0; i < room.members.size(); ++i) {
        Member& m = room.members[i];
        if (m.waiting) continue;
        const uint32_t group = m.group ? m.group : m.seats.size() > 1 ? static_cast<uint32_t>(256 + i) : 0;
        for (Seat& seat : m.seats) out.push_back({&seat, group});
    }
    return out;
}

}  // namespace

size_t carsOf(const State& room) {
    size_t players = 0;
    for (const Member& m : room.members) players += m.waiting ? 0 : m.seats.size();
    return room.settings.rules.computerCars ? std::max(players, match::carsAtLeast(room.settings.variant)) : players;
}

void clearLots(State& room) {
    for (Member& m : room.members) for (Seat& seat : m.seats) seat.team = 0;
}

void drawLots(State& room, uint32_t seed) {
    const auto all = playing(room);
    const size_t cars = carsOf(room), teams = match::teamsFor(cars);
    if (std::ranges::none_of(all, [](const Drawn& d) { return d.seat->team; })) {
        std::vector<uint32_t> groups;
        for (const Drawn& d : all) groups.push_back(d.group);
        const auto team = divide(groups, cars, teams, seed);
        for (size_t i = 0; i < all.size(); ++i) all[i].seat->team = team[i];
        return;
    }

    std::mt19937 lot(seed);
    const size_t most = (cars + teams - 1) / teams, large = cars % teams ? cars % teams : teams;  // so many teams have the most cars
    std::vector<size_t> size(teams + 1);
    for (const Drawn& d : all) {
        if (d.seat->team > teams) d.seat->team = 0;
        if (d.seat->team) ++size[d.seat->team];
    }
    const auto full = [&] { return static_cast<size_t>(std::count(size.begin() + 1, size.end(), most)); };
    const auto friends = [&](const Drawn& of, size_t team) {
        return !of.group ? 0 : std::ranges::count_if(all, [&](const Drawn& d) { return d.seat != of.seat && d.group == of.group && d.seat->team == team; });
    };
    for (;;) {
        const size_t largest = static_cast<size_t>(std::max_element(size.begin() + 1, size.end()) - size.begin());
        if (size[largest] < most || (size[largest] == most && full() <= large)) break;
        const Drawn* goes = nullptr;
        std::tuple<std::ptrdiff_t, uint32_t> least;
        for (const Drawn& d : all) {
            if (!d.seat->team || size[d.seat->team] != size[largest]) continue;
            const std::tuple cost{static_cast<std::ptrdiff_t>(friends(d, d.seat->team)), static_cast<uint32_t>(lot())};
            if (!goes || cost < least) goes = &d, least = cost;
        }
        --size[goes->seat->team];
        goes->seat->team = 0;
    }
    for (const Drawn& d : all) {
        if (d.seat->team) continue;
        size_t best = 0;
        std::tuple<std::ptrdiff_t, size_t, uint32_t> least;
        const bool another = full() < large;
        for (size_t t = 1; t <= teams; ++t) {
            if (size[t] >= most || (size[t] + 1 == most && !another)) continue;
            const std::tuple cost{-static_cast<std::ptrdiff_t>(friends(d, t)), size[t], static_cast<uint32_t>(lot())};
            if (!best || cost < least) best = t, least = cost;
        }
        d.seat->team = static_cast<uint8_t>(best);
        ++size[best];
    }
}

}  // namespace rerun::online::lobby
