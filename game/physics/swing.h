#pragma once
#include <cmath>

#include "physics/space.h"

namespace rerun::physics {

// PS2 0x1f3e50, 0x1f3c90: the z axis of `q` onto `to`, both of length 1, by the shortest way
inline void swingUp(Q4& q, const V3& to) {
    const V3 up = axisZ(q), axis = cross(up, to);
    const f32 length = std::sqrt(squared(axis)), along = dot(up, to);
    if (length > 0) {
        const auto half = sineCosine(0.5 * arcTangent(length, along));
        const V3 v = axis * (half.sine / length);
        q = multiply({half.cosine, v.x, v.y, v.z}, q);
    } else if (along < 0) turnAbout(q, 0, 3.1415927f);
}

}  // namespace rerun::physics
