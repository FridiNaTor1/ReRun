#pragma once
// One of the four cannons of the broadside (jh_BroadsideCannon, 0x2b287c), which come out of the car's sides
#include "world/pack.h"

namespace rerun::funcs {

struct BroadsideCannon : world::Func {
    using Func::Func;
    virtual void fire() = 0;            // 0xeb7a0: a shell, when it is out
    virtual void close() = 0;           // 0xeb170: goes in and then away
    virtual double seconds() const = 0;  // until it is out
};

}  // namespace rerun::funcs
