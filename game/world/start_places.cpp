// Ours: where cars start when there are more of them than an arena has places. A program has found them, each tried with every edition's files.
#include <algorithm>
#include <iterator>
#include <span>
#include <string>
#include <string_view>

#include "io/text.h"
#include "physics/space.h"
#include "world/match_grid.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Spot {
    int16_t x, y, z;  // eighths
    int16_t turn;     // degrees
};
struct Arena {
    std::string_view name;
    std::span<const Spot> around, behind;  // behind the grid of a Gate Relay, the nearest first; else all over the arena, those with the most room first
    std::span<const Spot> teams, rows;     // the same for groups of four
};

#include "world/start_places.inc"

// By the Xbox's rules cars swim, slowly and without their wheels, and a team would begin in the water: there these groups come after all others
struct Wet {
    std::string_view arena;
    uint16_t teams, rows;  // a bit for each group
};
constexpr Wet kWet[] = {
    {"ds1", 1 << 5, 0}, {"jg1", 1 << 1 | 1 << 9, 1 << 13 | 1 << 15}, {"jg2", 1 << 3 | 1 << 12 | 1 << 15, 0}, {"tr2", 1 << 15, 1 << 8 | 1 << 12 | 1 << 14}, {"tr1", 0, 1 << 7 | 1 << 12 | 1 << 14},
};

const Arena* arenaOf(const World& world) {
    if (world.setup.level.size() < 6) return nullptr;
    const auto arena = std::ranges::find(kArenas, lowerText(world.setup.level).substr(3, 3), &Arena::name);
    return arena == std::end(kArenas) ? nullptr : arena;
}
physics::Pose poseOf(const Spot& spot) {
    const auto half = physics::halfTurn(spot.turn * (3.1415927 / 180));
    return {{spot.x * 0.125, spot.y * 0.125, spot.z * 0.125 + 0.25}, {half.cosine, 0, 0, half.sine}};
}

}  // namespace

std::vector<std::vector<physics::Pose>> teamStarts(const World& world, size_t groups) {
    std::vector<std::vector<physics::Pose>> out;
    const Arena* arena = arenaOf(world);
    if (!arena) return out;
    const bool race = world.setup.mode == pita::GameMode::Race;
    const auto spots = race ? arena->rows : arena->teams;
    const auto* wet = world.setup.rules.overdrive() ? std::end(kWet) : std::ranges::find(kWet, arena->name, &Wet::arena);
    const unsigned last = wet == std::end(kWet) ? 0 : race ? wet->rows : wet->teams;
    for (const bool dry : {true, false})
        for (size_t at = 0; at + match::kTeamAtMost <= spots.size() && out.size() < groups; at += match::kTeamAtMost) {
            if ((last >> at / match::kTeamAtMost & 1) == dry) continue;
            auto& group = out.emplace_back();
            for (const Spot& spot : spots.subspan(at, match::kTeamAtMost)) group.push_back(poseOf(spot));
        }
    return out;
}

void addStarts(World& world, size_t cars) {
    auto& places = world.startPlaces;
    world.standsWait = 1;
    if (places.empty() || cars <= places.size()) return;
    world.standsWait = std::max(0.25f, static_cast<float>(places.size()) / static_cast<float>(cars));
    const Arena* arena = arenaOf(world);
    if (!arena) return;
    const auto spots = world.setup.mode == pita::GameMode::Race ? arena->behind : arena->around;
    for (const Spot& spot : spots.first(std::min(spots.size(), cars - places.size()))) places.push_back({poseOf(spot), 0});
}

}  // namespace rerun::world
