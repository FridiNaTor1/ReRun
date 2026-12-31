#include "funcs/launch.h"

#include <algorithm>
#include <cmath>

#include "funcs/car.h"
#include "physics/number.h"

namespace rerun::funcs {

using physics::V3;

namespace {

V3 wayTo(const world::Func& launcher, const world::Pack& comes) {
    const V3 away = comes.root().place().position - launcher.worldPoint();
    V3 way = -away;
    physics::normalize(way);
    return way;
}

}  // namespace

double speedAt(const world::Func& launcher, const world::Pack& comes, const Approach& how) {
    const V3 v = comes.root().speed().linear;
    if (!how.towards) return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    const V3 way = wayTo(launcher, comes);
    return v.z * way.z + v.y * way.y + way.x * v.x;
}

double angleAt(const world::Func& launcher, const world::Pack& comes, const Approach& how) {
    V3 way = how.byPlace ? wayTo(launcher, comes) : comes.root().speed().linear, axis = physics::axisX(launcher.worldPlace().turn);
    physics::normalize(way), physics::normalize(axis);
    if (how.flat) {
        way.z = axis.z = 0;
        physics::normalize(way), physics::normalize(axis);
    }
    const physics::f32 along = axis.z * way.z + axis.y * way.y + axis.x * way.x;
    return physics::arcCosine(std::clamp<double>(along, -1, 1));
}

void loseHold(const world::Pack& pack, double seconds, bool untilGround) {
    using Control = physics::CarControl;
    constexpr uint8_t kLoose = Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer;
    if (Car* car = carOf(pack)) car->takeOver(seconds, 2, untilGround ? kLoose | Control::kEndsOnGround : kLoose);
}

}  // namespace rerun::funcs
