#pragma once
#include "world/pack.h"

namespace rerun::funcs {

// dp_weaponLaserBolt: one shot of the laser
struct LaserBolt : world::Func {
    using Func::Func;
    world::Ref<world::Pack> by;        // +14
    world::Ref<world::Object> weapon;  // +18
};

}  // namespace rerun::funcs
