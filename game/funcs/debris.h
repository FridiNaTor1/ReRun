#pragma once
// What flies about when something breaks or hits something: smoke, splinters, sparks. smoosh_handler and cf_DamageFx share it.
// The original leaves some of the smoke out when the console is behind with its steps (0x2be024); here it never is.
#include <string>

#include "physics/space.h"
#include "world/pack.h"

namespace rerun::funcs {

// How big a pack is, for how much of it flies: its biggest frame, never above `most`. 0x51e90, 0xb3880
physics::f32 sizeOfBreak(const world::Pack& pack, double most);

// 0x4ff20: away from a surface that looks along the z axis of `from`
void puffs(world::World& world, const std::string& batch, int count, const physics::Pose& from, physics::f32 fast);
// 0x50200, 0xb3230: each goes its own way and turns; `up`: only upwards, and faster
void splinters(world::World& world, const std::string& batch, int count, const physics::Pose& from, bool up);
// 0x50e40, 0xb36a0: particles of one pack, up to so fast along each axis
// `dice`: another than the world's, for sparks that not every machine of a room throws in this way
void sparks(world::World& world, const std::string& batch, int count, const physics::Pose& from, double fast, world::Random* dice = nullptr);
// The flash of it, as big as signal 1 says
void flash(world::World& world, const std::string& batch, const physics::Pose& at, physics::f32 size);

}  // namespace rerun::funcs
