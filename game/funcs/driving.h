#pragma once
// Overdrive's computer drivers. HD 3204bc, 2817d8 and 2afcec.
#include <algorithm>
#include <cmath>

#include "physics/space.h"

namespace rerun::funcs::driving {

constexpr float interpolate(float d, float low, float middle, float high) {
    const float u = std::min(2 * d, 1.0f), v = std::max(2 * d - 1, 0.0f);
    return middle * (u - v) + low * (1 - u) + high * v;
}

constexpr float assisted(float difficulty, float power) {
    return std::min(1.0f, power * difficulty);
}

// HD 289dec, PAL 1c0720. The wheels can get more help than the aiming calculation.
constexpr float traction(float difficulty, float power) {
    return std::clamp(power * difficulty * 2, 0.75f, 5.0f);
}

inline void correctAim(physics::V3& direction, float q, float beat) {
    const float phase = 2 * (beat - std::floor(beat)) - 1;
    const float error = interpolate(q, 0.5f, 0, 0.25f * phase * phase);
    const physics::f32 x = direction.x;
    direction.x += direction.y * error;
    direction.y += -x * error;
}

// PS2 1b87ec. The terms are added, including the signs of the rounded coordinates.
inline uint32_t position(const physics::V3& at) {
    const auto cell = [](physics::f32 v) { return static_cast<uint32_t>(static_cast<int64_t>(std::round(v.value()))); };
    return cell(at.x) + (cell(at.y) << 11) + (cell(at.z) << 22);
}

}  // namespace rerun::funcs::driving
