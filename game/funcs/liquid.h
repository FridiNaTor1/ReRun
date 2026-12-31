#pragma once
// jh_Liquid as others use it (jh_PiranhaController)
#include <vector>

#include "physics/number.h"
#include "world/pack.h"

namespace rerun::funcs {

void graveyardLiquid(world::Pack& water);

struct Basin {
    virtual std::vector<world::Weak<world::Pack>> inside() const = 0;  // +2c: what is in it, the first to come in first
    virtual double depthOf(const world::Pack& pack) const = 0;         // 0xcc400: how far its lower end is below the surface
protected:
    ~Basin() = default;
};

}  // namespace rerun::funcs
