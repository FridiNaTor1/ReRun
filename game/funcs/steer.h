#pragma once
// Turns what hangs on a joint of its own, by the speeds that the joint gets (how a gun follows its target)
#include "physics/body.h"
#include "world/pack.h"

namespace rerun::funcs {

// 0x10c5e0: towards that turn, a `rate` of what is missing each second; how depends on the joint. Something stronger than 5 may hold it.
void turnTo(physics::Frame& frame, const physics::Q4& turn, float rate);
// 0xddad0: its x towards that point, z as it is
void lookAt(physics::Frame& frame, const physics::V3& at, float rate);

}  // namespace rerun::funcs
