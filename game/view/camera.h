#pragma once
#include <array>
#include <cstdint>

#include "math/transform.h"

namespace rerun::view {

// Axes: to the right, up, forward. `focal` is the original's fov (0x2a25e0, 0.5): at 4:3 the picture is as wide as the
// distance divided by it. A wider picture shows more at the sides.
struct Camera {
    Transform place{{0, 0, 0}, {{{0, -1, 0}, {0, 0, 1}, {1, 0, 0}}}};
    float focal = 0.5f;
    float nearest = 0.25f, farthest = 2000.0f;  // g_ViewNearZ; a level brings its own farthest

    // For pictures between two steps: which of the views it is, and how often it was put somewhere else
    uint8_t view = 0;
    uint32_t jumps = 0;

    float upwards() const { return 2.0f * focal * (4.0f / 3.0f); }

    // Four rows: clip[i] = dot(row[i], world)
    std::array<float, 16> rows(float aspect) const {
        const float depth = farthest / (farthest - nearest);
        const float scale[4] = {upwards() / aspect, upwards(), depth, 1};
        std::array<float, 16> m{};
        for (size_t row = 0; row < 4; row++) {
            const Vec3& axis = place.axis[row < 2 ? row : 2];
            for (size_t i = 0; i < 3; i++) m[row * 4 + i] = axis[i] * scale[row];
            m[row * 4 + 3] = -dot(axis, place.position) * scale[row];
        }
        m[11] -= nearest * depth;
        return m;
    }

    // From a place, looking at `turn` on the ground (0: along x, against the clock) and `tilt` up from it
    static Camera at(const Vec3& position, float turn, float tilt) {
        Camera out;
        const Vec3 forward{std::cos(turn) * std::cos(tilt), std::sin(turn) * std::cos(tilt), std::sin(tilt)};
        const Vec3 right{std::sin(turn), -std::cos(turn), 0};
        out.place = {position, {right, cross(right, forward), forward}};
        return out;
    }
};

}  // namespace rerun::view
