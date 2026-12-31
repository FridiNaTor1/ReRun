#include "funcs/flight.h"

#include <cmath>

#include "funcs/moves.h"
#include "funcs/weapon.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::V3;

V3 anglesOf(const physics::Axes& m) {
    const double down = -m[1].z.value(), square = 1.0 - down * down;
    if (square <= 0) return {};
    const double flat = std::sqrt(square), by = 1.0 / flat;
    V3 out;
    if (flat < 1e-06) {
        out.z = -physics::arcTangent(0, 1);
        out.y = -physics::arcTangent(-m[2].x, m[0].x);
    } else {
        out.z = -physics::arcTangent(m[1].x * by, m[1].y * by);
        out.y = -physics::arcTangent(m[0].z * by, m[2].z * by);
    }
    out.x = -physics::arcTangent(down, flat);
    return out;
}

void setCanFly(world::Pack* car, bool on) {
    if (car && (on || car->notes.find<world::CanFly>())) car->notes.get<world::CanFly>().on = on;
}

void dropOtherWings(world::Pack& car, const world::Pack& own) {
    for (const world::Ref<world::Pack>& pack : car.children)
        if (pack.get() != &own && (dynamic_cast<Weapon*>(pack->find("jh_FlightController", false)) || dynamic_cast<Weapon*>(pack->find("jh_Helicopter", false))))
            pack->detachLater(true);
}

}  // namespace rerun::funcs
