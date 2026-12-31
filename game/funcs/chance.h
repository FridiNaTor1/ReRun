#pragma once
// How the weapons turn a random number into a part (written out at each place in the original)
#include "physics/space.h"
#include "world/random.h"

namespace rerun::funcs {

inline double part(world::Random& random) { return random.next() * static_cast<double>(3.051851e-05f); }         // 0 to 1
inline double aside(world::Random& random) { return random.next() * static_cast<double>(6.103702e-05f) - 1.0; }  // -1 to 1

// Up to `spread` around `middle`, x first
inline physics::V3 aside(world::Random& random, const physics::V3& middle, const physics::V3& spread) {
    const physics::f32 x = aside(random) * spread.x + middle.x;
    const physics::f32 y = aside(random) * spread.y + middle.y;
    const physics::f32 z = aside(random) * spread.z + middle.z;
    return {x, y, z};
}

}  // namespace rerun::funcs
