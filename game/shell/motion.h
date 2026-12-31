#pragma once
// The movements that all pages share, as functions of the time in seconds: the same at any picture rate.
#include <algorithm>
#include <cmath>

namespace rerun::shell {

// 0x17f90: up and down around 1 (or `base`) in straight lines, once in `period`: what is chosen breathes like this
inline float pulse(double time, float amount = 0.1875f, float period = 1, float base = 1) {
    const double turns = time / period, at = turns - std::floor(turns);
    const double wave = at < 0.25 ? at * 4 : at < 0.75 ? 2 - at * 4 : at * 4 - 4;
    return static_cast<float>(wave) * amount + base;
}

// 0x1b2d0: a thing falls in the first half and gives way when it lands, by `give`; 0 to 1 is the whole of it
struct Fall {
    float fallen = 0;  // 0 to 1
    float high = 1;    // its height after landing: below 1 pressed together, above 1 stretched
    float place() const { return fallen - (high - 1); }  // where its foot is, as the pages use it
};
inline Fall fall(double x, float give = 0.125f) {
    if (x < 0.5) return {static_cast<float>(x * 2), 1};
    if (x > 1) return {1, 1};
    // Three curves of the second degree: 1, pressed, stretched, 1
    const float less = 1 - give, more = 1 + give;
    const float t = static_cast<float>((x - 0.5) * 2);
    const auto curve = [](float u, float a, float b, float c) { return (1 - u) * (1 - u) * a + 2 * u * (1 - u) * b + u * u * c; };
    if (t <= 1 / 3.0f) return {1, curve(t * 3, 1, less, (less + more) / 2)};
    if (t <= 2 / 3.0f) return {1, curve((t - 1 / 3.0f) * 3, (less + more) / 2, more, (more + 1) / 2)};
    return {1, curve((t - 2 / 3.0f) * 3, (more + 1) / 2, 1, 1)};
}

// True in the one step in which a time passes `mark`
inline bool passes(double now, double step, double mark) { return now >= mark && now - step < mark; }

}  // namespace rerun::shell
