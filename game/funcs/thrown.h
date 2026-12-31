#pragma once
// What the launchers with a bent arm throw (dp_weaponTorpedoLauncher): cleavers and saw blades (dp_torpedo), portable holes (dp_portableHole)
#include <cstddef>

#include "world/pack.h"

namespace rerun::funcs {

struct Thrown {
    // Before it lets go of the arm: at whom (null for a hole, or when nobody is chosen), by which car, with which weapon
    virtual void thrown(world::Pack* target, world::Pack& by, world::Object& weapon) = 0;
    // One that another machine has thrown and that is on its way here (authority.cpp). It keeps its place and speed. The weapon may be gone
    virtual void flying(world::Pack& by, world::Object* weapon) = 0;

protected:
    ~Thrown() = default;
};

// The hands of the launcher, for a cleaver that comes back
struct Hands {
    virtual int handOf(const world::Pack& missile) const = 0;      // which one has thrown it; -1: none
    virtual const physics::Frame& placeOf(size_t hand) const = 0;  // 0x9be80
    virtual void catchIt(size_t hand) = 0;                         // 0x9beb0

protected:
    ~Hands() = default;
};

physics::Pose uprightPlace(const world::Pack& pack);  // 0xa9570: a car's place, upright on the ground under its wheels as long as it does not lean too much

}  // namespace rerun::funcs
