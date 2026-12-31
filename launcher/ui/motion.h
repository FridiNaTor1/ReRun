#pragma once
// Movement by time: the same at any number of pictures a second.
#include <algorithm>
#include <cmath>

namespace rerun::ui {

// Pulled to its goal, over it and back, as things in cartoons move. `stiff`: how fast; `damping`: 1 comes to rest without going over
struct Spring {
    float at = 0, speed = 0;
    void step(float goal, float dt, float stiff = 16, float damping = 0.35f) {
        for (dt = std::min(dt, 0.1f); dt > 0; dt -= 1 / 480.0f) {
            const float part = std::min(dt, 1 / 480.0f);
            speed += (stiff * stiff * (goal - at) - 2 * damping * stiff * speed) * part;
            at += speed * part;
        }
    }
    bool rests(float goal) const { return std::abs(goal - at) < 0.002f && std::abs(speed) < 0.02f; }
};

inline float eased(float part) {  // 0 to 1, slow at both ends
    part = std::clamp(part, 0.0f, 1.0f);
    return part * part * (3 - 2 * part);
}
// Falls from 0 to 1, bounces twice on it
inline float dropped(float part) {
    part = std::clamp(part, 0.0f, 1.0f);
    if (part < 0.5f) return part * part * 4;
    const float once = (part - 0.72f) / 0.22f, twice = (part - 0.97f) / 0.03f;
    return part < 0.94f ? 1 - 0.09f * (1 - once * once) : 1 - 0.015f * std::max(0.0f, 1 - twice * twice);
}

}  // namespace rerun::ui
