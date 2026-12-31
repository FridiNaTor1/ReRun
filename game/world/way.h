#pragma once
// Which of the arena's paths a pack is nearest to, and where along it (0x1ab460): trees push cars back onto it, races and computer drivers
// go by it. Asked for when somebody needs it, at most once a step; it goes along with the pack from path to path.
#include <array>

#include "funcs/path.h"
#include "world/note.h"

namespace rerun::world {

struct Way {
    enum Side : uint8_t { From = 0, To = 1, Between = 2 };  // which gate of the path it stands at
    static constexpr uint8_t kLost = 8;

    Weak<Path> path;              // +0
    physics::f32 part = 0;        // +4: 0 to 1
    bool changed = false;         // +8: another path or side since whoever reads it has cleared it
    bool onlyOpen = false;        // +9: only paths whose flags[1] is 0
    uint8_t side = 0;             // +a
    uint8_t misses = 0;           // +b
    Weak<Func> aim;               // +c: the gate or path that it is on the way to; for whoever sets it
    float time = 0;               // +10: when it was last right
    // The original takes the place of its record in memory (0x1ab37a): which of 8 groups of steps counts a miss
    uint32_t turnOf = 0;

    void search(const physics::V3& point, World& world);  // 0x1ab120
    void follow(const physics::V3& point, World& world);  // 0x1ab180
    // 0x1aa140: where that is, and which way it goes there
    void at(physics::V3& place, physics::V3& way) const;
    void state(StateHash& h) const;

private:
    void find(const std::vector<Path*>& among, const physics::V3& point);  // 0x1aac90
};

// 0x2c00c0: the original keeps one for each pack and way of asking
struct Ways final : Note {
    std::array<Way, 2> of;
    std::array<bool, 2> known{};
    void state(StateHash& h) const override;
};
physics::V3 landingOnPath(World& world, const physics::V3& point);  // PS2 0x1838e0, after a dip in a bog
Way& wayOf(Pack& pack, bool onlyOpen = false);  // 0x1ab460: right for this step

}  // namespace rerun::world
