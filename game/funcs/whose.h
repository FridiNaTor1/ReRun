#pragma once
// Whose something is that has hit or set off something else
#include "world/pack.h"

namespace rerun::funcs {

// A function that knows it: dwDamager (+14), jh_Bullet (+30), jh_Explosion (+2c), jh_Exploder (+20), dp_weaponLaserBolt (+14)
struct Owned {
    virtual world::Pack* whose() const = 0;
protected:
    ~Owned() = default;
};

// 0x10b9f0: the car itself, or whose the thing is by the first of those functions in its pack; else null
world::Pack* whoseIs(const world::Pack& pack);

}  // namespace rerun::funcs
