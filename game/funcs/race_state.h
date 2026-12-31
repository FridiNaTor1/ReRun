#pragma once
#include "funcs/ai.h"
#include "funcs/match_parts.h"

namespace rerun::funcs {

// The computer's driver in a race (rtf_state_race 0x2b2550)
struct RaceState final : State, world::RaceDriver {
    using State::State;

    // +28: the gate, or path, to get to. The race sets it (0x1bdfa0 from 0x82580)
    world::Weak<world::Func> to;
    void driveTo(world::Func* gate) override { to = gate; }
    double weight = 0;  // l1 +40: the Xbox's cars have their own each, the later editions one for all

    void runs(bool on) override;     // 0x1be000
    void judge(Ai&) override;        // 0x1bdf30
    void drive(Order&) override;     // 0x1be0a0
    void state(world::StateHash&) const override;
};

}  // namespace rerun::funcs

namespace rerun::world {
void giveRaceOrders(Level& level);
}  // namespace rerun::world
