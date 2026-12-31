#pragma once
// Whether something of the arena stands between a place and a car
#include "world/world.h"

namespace rerun::funcs {

bool inSight(const world::World& world, const physics::V3& from, const world::Pack& car);  // 0x10bde0

}  // namespace rerun::funcs
