#pragma once
#include "funcs/planner.h"

namespace rerun::funcs {

// rtf_player (0x2b2258): a player drives this car. Every car has one; it is switched on in the players' cars, and rtf_ai off
class PlayerFunc final : public Planner {
public:
    using Planner::Planner;
    size_t number = 0;  // +8c: in World::players; World::placePlayers gives it

    void step() override;
    void state(world::StateHash&) const override;
};

}  // namespace rerun::funcs
