#pragma once
// What others ask of an animation (rtf_key_frame)
#include "world/pack.h"

namespace rerun::funcs {

class Animation : public world::Func {
public:
    using Func::Func;
    virtual float begins() const = 0;  // l1 +34, seconds; 0: the first pose, or the only one, that is switched
    virtual float ends() const = 0;    // with all poses that belong to it while it runs
};

}  // namespace rerun::funcs
