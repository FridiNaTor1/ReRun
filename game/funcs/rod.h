#pragma once
// rtf_rod as others use it (jh_GiantMagnetCrane, jh_Rope)
#include "world/pack.h"

namespace rerun::funcs {

struct Rod {
    virtual void holdOn(world::Frame& other, const physics::V3& there) = 0;  // 0x1c5580: its other end, at a place in the world
    virtual std::pair<world::Frame*, physics::V3> held() const = 0;          // +20, +14: that frame, and the place in it
    virtual float length() const = 0;                                        // l1 +3c, as the file has it
protected:
    ~Rod() = default;
};

}  // namespace rerun::funcs
