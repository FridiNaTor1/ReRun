// A player drives a car: what the hands do goes to the car and its weapons.
#include "funcs/player.h"

#include "world/behaviours.h"

namespace rerun::funcs {

// 0x1bdc80
void PlayerFunc::step() {
    if (!(world.ticks() & 0x3f)) {
        chooseTargets();
        if (!world.setup.rules.overdrive()) feel();
    }
    // PS2 0x1d5780, HD 0x2a2de4. Each planner checks aim on its own alternating steps.
    const uint32_t clock = world.setup.rules.overdrive() ? turn() : world.ticks();
    if (!(clock & 7)) aim(false, false);
    if (!car || !car->acts() || number >= world.players.size()) return;
    using Input = match::PlayerInput;
    const Input input = world.players[number].input;
    // Without anything for the second trigger both do the same
    bool two = false;
    for (const world::Weak<Weapon>& weapon : weapons) two |= weapon && weapon->slot == 3;
    pull(0, input.held(Input::kPersonalWeapon) || (!two && input.held(Input::kWeapon)));
    pull(1, input.held(Input::kWeapon));
    // The third one (`p0_trigger_2`, +18) and `p0_jump` (+15: throwUpright) have no button on the disc
    if (!car) return;
    physics::Car& to = car->car;
    to.thrust = Input::value(input.thrust);
    to.steer = Input::value(input.turn);
    to.reverse = Input::value(input.reverse);
    to.tilt = Input::value(input.pitch);
    // The later versions' moves; with the Xbox's rules a step does not see them (World::step). HD 0x2a3264
    const auto stick = [&](Input::Button one, Input::Button other) { return static_cast<float>(input.held(one)) - static_cast<float>(input.held(other)); };
    to.wish = {stick(Input::kStuntUp, Input::kStuntDown), stick(Input::kStuntLeft, Input::kStuntRight), input.held(Input::kBoost),
               input.held(Input::kShoulderLeft), input.held(Input::kShoulderRight)};
}

void PlayerFunc::state(world::StateHash& h) const {
    Planner::state(h);
    h.add(static_cast<uint32_t>(number));
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_player, rerun::funcs::Planner::Shared, rerun::funcs::PlayerFunc);
}
