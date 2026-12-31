#pragma once
// Places in space as the original keeps them (0x30 bytes): a position and three axes, a point p comes to
// position + p.x * axis[0] + p.y * axis[1] + p.z * axis[2]. The world is right-handed, z is up, a unit is a metre.
#include <array>
#include <cmath>

namespace rerun {

using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>;  // w x y z

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalized(const Vec3& a) {
    const float l = length(a);
    return l > 0 ? a * (1.0f / l) : a;
}

struct Transform {
    Vec3 position{};
    std::array<Vec3, 3> axis{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

    Vec3 turn(const Vec3& v) const { return axis[0] * v[0] + axis[1] * v[1] + axis[2] * v[2]; }
    Vec3 operator()(const Vec3& p) const { return position + turn(p); }
    // First `inner`, then this
    Transform operator*(const Transform& inner) const {
        return {(*this)(inner.position), {turn(inner.axis[0]), turn(inner.axis[1]), turn(inner.axis[2])}};
    }

    static Transform from(const Vec3& position, const Quat& q) {
        const float w = q[0], x = q[1], y = q[2], z = q[3];
        return {position,
                {{{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)},
                  {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)},
                  {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}}}};
    }
};

}  // namespace rerun
