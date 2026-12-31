#pragma once
// The camera of the winner's scene (0x75000, its first part). It begins where the last camera of the match stands and goes round whom the scene shows.
// The match stands still by then and nothing of this leads back into it: each machine may look for as long as its players do.
#include <optional>

#include "funcs/match_parts.h"
#include "physics/body.h"
#include "world/picture.h"

namespace rerun::world {

class World;

class WinnersCamera {
public:
    // Both of a match that stands still. `from`: the player's camera where it begins, else the last one's as in the original
    WinnersCamera(const World& world, const WinController::Scene& scene, std::optional<size_t> from = {});

    // One picture of the original. `seconds` since the match stands still; `atTable`: it goes back to the side where it began
    void step(float seconds, bool atTable);
    SeenCamera seen() const { return {place_, before_, jumps_, lookAt_, {}}; }

    // For the tests
    float distance() const { return distance_.value(); }
    const physics::V3& speed() const { return speed_; }

private:
    void move(float seconds, bool atTable);
    bool flightBlocked(float seconds, bool atTable) const;
    void cut(float seconds, bool atTable);
    const World& world_;
    const WinController::Scene& scene_;
    physics::V3 lookAt_, speed_;
    physics::Pose place_, before_;
    uint32_t jumps_ = 0;
    physics::f32 distance_ = 5;  // +4c, times root 3
    physics::V3 target_;
    const Pack* planned_ = nullptr;  // ours, under Overdrive: the flight to it is known. Where it leads through a hill there is none
};

}  // namespace rerun::world
