// Something tall and soft that leans over: its top goes down so that it stays as long as it is
#pragma once
#include <cmath>

#include "physics/soft_body.h"
#include "physics/space.h"

namespace rerun::funcs {

// `side` in the frame's own directions, of length one; `far` at most `tall`
inline void leanOver(physics::SoftBody& body, const physics::Pose& at, const physics::V3& side, double far, double tall, double frequency) {
    using physics::f32;
    using physics::V3;
    const V3 aside(side.x * far, side.y * far, side.z * far);
    const V3 down = rotateBack(at.turn, {0, 0, std::sqrt(tall * tall - far * far) - tall});
    const V3 middle(down.x * 0.375 + aside.x * 0.375, f32(down.y * 0.375) + aside.y * 0.375, f32(down.z * 0.375) + f32(aside.z * 0.375));
    body.bendTo({V3(), middle, down + aside}, frequency, 0);
}

}  // namespace rerun::funcs
