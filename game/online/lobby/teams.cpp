#include "online/lobby/teams.h"

#include <algorithm>
#include <functional>
#include <map>
#include <random>
#include <utility>

namespace rerun::online::lobby {

std::vector<uint8_t> divide(std::span<const uint32_t> groups, size_t cars, size_t teams, uint32_t seed) {
    std::vector<uint8_t> out(groups.size());
    if (!teams) return out;
    cars = std::max(cars, groups.size());
    std::mt19937 lot(seed);  // the standard fixes its numbers, but not what std::shuffle makes of them
    const auto shuffle = [&lot](auto& list) {
        for (size_t i = list.size(); i > 1; --i) std::swap(list[i - 1], list[lot() % i]);
    };

    std::vector<size_t> room(teams, cars / teams);
    for (size_t i = 0; i < cars % teams; ++i) ++room[i];
    shuffle(room);
    const size_t largest = std::ranges::max(room);

    std::map<uint32_t, std::vector<size_t>> together;
    std::vector<std::vector<size_t>> parts;
    for (size_t i = 0; i < groups.size(); ++i)
        if (groups[i]) together[groups[i]].push_back(i);
        else parts.push_back({i});
    for (auto& [_, players] : together) {
        shuffle(players);
        const size_t pieces = (players.size() + largest - 1) / largest;
        for (size_t piece = 0, from = 0; piece < pieces; ++piece) {
            const size_t count = players.size() / pieces + (piece < players.size() % pieces);
            parts.emplace_back(players.begin() + static_cast<std::ptrdiff_t>(from), players.begin() + static_cast<std::ptrdiff_t>(from + count));
            from += count;
        }
    }
    shuffle(parts);
    // The large ones first. Each goes where it just fits, somebody alone anywhere
    std::ranges::stable_sort(parts, std::greater{}, &std::vector<size_t>::size);
    for (size_t at = 0; at < parts.size(); ++at) {
        auto& part = parts[at];
        std::vector<size_t> fits;
        for (size_t t = 0; t < teams; ++t)
            if (room[t] >= part.size()) fits.push_back(t);
        size_t team = 0;
        if (fits.empty()) {  // no team has so many places left: as many as go in where the most are
            team = static_cast<size_t>(std::ranges::max_element(room) - room.begin());
            std::vector<size_t> rest(part.begin() + static_cast<std::ptrdiff_t>(room[team]), part.end());
            part.resize(room[team]);
            const auto next = std::find_if(parts.begin() + static_cast<std::ptrdiff_t>(at) + 1, parts.end(), [&](const auto& p) { return p.size() < rest.size(); });
            const std::vector<size_t> here = part;
            parts.insert(next, std::move(rest));
            for (const size_t player : here) out[player] = static_cast<uint8_t>(team + 1);
            room[team] -= here.size();
            continue;
        }
        if (part.size() == 1) {  // by lot, and a team with more places is as much more likely
            size_t left = 0;
            for (const size_t t : fits) left += room[t];
            size_t ticket = lot() % left;
            for (const size_t t : fits) {
                team = t;
                if (ticket < room[t]) break;
                ticket -= room[t];
            }
        } else team = *std::ranges::min_element(fits, {}, [&](size_t t) { return room[t]; });
        for (const size_t player : part) out[player] = static_cast<uint8_t>(team + 1);
        room[team] -= part.size();
    }
    return out;
}

}  // namespace rerun::online::lobby
