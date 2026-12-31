#pragma once
// How the launchers throw a pack that is on its way
#include "world/pack.h"
#include "world/world.h"

namespace rerun::funcs {

// 0xe35b0: command zero to the round and its launch listeners.
void notifyLaunch(world::Pack& round);

// The speed that its root's joint goes for
void throwWith(world::Pack& pack, const physics::Motion& speed, uint8_t priority);
// 0x10c490: so that it falls onto that point after so many seconds; it turns on as it did. Gives back how fast it starts
physics::V3 lob(const world::World& world, world::Pack& pack, const physics::V3& at, float seconds);

// 0x10c0d0: so that it falls onto that point, `speed` fast along the ground and without turning. Gives back the seconds that it takes
float throwTo(const world::World& world, world::Pack& pack, const physics::V3& at, float speed, physics::Motion* motion = nullptr);

// 0x10c1d0: so that it falls onto that point when it starts at this angle over the ground (radians); at 0 it just goes along its own x axis,
// 50 fast. Gives back the seconds that it takes
float throwAt(const world::World& world, world::Pack& pack, const physics::V3& at, float angle);

void holdStill(world::Pack& pack);  // 0xbcfc0: it stops, and nothing weaker moves it in this step

}  // namespace rerun::funcs
