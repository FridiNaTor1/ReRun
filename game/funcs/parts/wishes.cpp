#include "funcs/wishes.h"

#include "funcs/player.h"

namespace rerun::funcs {

Wishes wishesOf(world::Pack& pack) {
    Wishes out;
    Planner* const planner = plannerOf(pack);
    const bool player = dynamic_cast<PlayerFunc*>(planner);
    if (player)
        for (const world::Player& one : pack.world.players)
            if (one.car.get() == &pack) {
                using Input = match::PlayerInput;
                return {Input::value(one.input.thrust), Input::value(one.input.turn), Input::value(one.input.pitch), Input::value(one.input.reverse),
                        {one.input.held(Input::kPersonalWeapon), one.input.held(Input::kWeapon), false}, false};
            }
    if (!planner) return out;
    out.triggers = planner->triggers;
    if (const Car* own = planner->car.get()) {
        const physics::Car& car = own->car;
        out.thrust = car.thrust, out.turn = car.steer, out.pitch = car.tilt, out.reverse = car.reverse;
    }
    out.computer = !player;
    return out;
}

}  // namespace rerun::funcs
