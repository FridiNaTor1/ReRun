#pragma once
// What others ask of the lines behind something fast (dwSpeedLiner)
#include "world/pack.h"

namespace rerun::funcs {

class SpeedLines : public world::Func {
public:
    using Func::Func;
    virtual void rest(float seconds) = 0;  // 0x58ed0: no lines for so long, then one point after the other may start again
};

}  // namespace rerun::funcs
