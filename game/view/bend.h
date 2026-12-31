#pragma once
// How a bent frame of a thing gets its picture (physics/soft_body.h). All forms become one sum here, so that one shader draws them
// all (shaders/frames.glsl)
#include <array>
#include <cstdint>
#include <span>

#include "math/transform.h"
#include "physics/soft_body.h"

namespace rerun::view {

// Of the powers of a place's coordinates u, v, w, beginning with `axis`: number 9 i + 3 j + k goes with u^i v^j w^k. In the fourth
// numbers: of the first one the axis, of the next three what goes with u^3. A mixture of two of them is the shape between.
using Bend = std::array<std::array<float, 4>, 27>;

Bend bendOf(physics::SoftForm form, std::span<const physics::V3> coefficients);
// The same shape on a frame that stands at `to` instead of `from`
Bend moved(const Bend& bend, const Transform& from, const Transform& to);
Vec3 bentPlace(const Bend& bend, const Vec3& p);

}  // namespace rerun::view
