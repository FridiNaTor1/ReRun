#pragma once
// What the freeze ray and the shrink ray have in common
#include "physics/soft_body.h"
#include "world/world.h"

namespace rerun::funcs {

// 0x9e5d0, 0xa5449: the weapon turns to `axes` and trembles, one way and the other; `axes` keeps the trembling
void wag(world::World& world, physics::SoftBody& body, physics::Axes& axes);

}  // namespace rerun::funcs
