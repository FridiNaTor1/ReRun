#pragma once
// DS2's rock slide: a controller, and the rocks that ask it (jh_RockSlideController, jh_RockSlideRock)
#include "world/pack.h"

namespace rerun::funcs {

struct RockSlide {
    virtual void release() = 0;              // vtable +20, 0xda5c0
    virtual bool ready() const = 0;          // +15
    virtual world::Pack* killer() const = 0; // 0xd9a60: who has set it off, null: nobody
    virtual int points() const = 0;          // for a car that a rock flattens
    virtual bool holds(int32_t group, int32_t number) const = 0;  // whether rocks with these numbers are its own
protected:
    ~RockSlide() = default;
};

}  // namespace rerun::funcs
