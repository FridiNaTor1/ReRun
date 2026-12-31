#pragma once
// Vectors, turns and places of the simulation, with the original's order of operations (0x1dc180 to 0x1e3330).
// A turn is w x y z. A Frame33 is three axes one after the other, as in the original's memory.
#include <array>
#include <cmath>

#include "math/transform.h"
#include "physics/number.h"

namespace rerun::physics {

struct V3 {
    f32 x, y, z;

    constexpr V3() = default;
    constexpr V3(double a, double b, double c) : x(a), y(b), z(c) {}
    constexpr V3(const Vec3& v) : x(v[0]), y(v[1]), z(v[2]) {}
    constexpr operator Vec3() const { return {x.value(), y.value(), z.value()}; }

    f32& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    const f32& operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};

inline V3 operator+(const V3& a, const V3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator-(const V3& a) { return {-a.x, -a.y, -a.z}; }
inline V3 operator*(const V3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3& operator+=(V3& a, const V3& b) { return a = a + b; }
inline V3& operator-=(V3& a, const V3& b) { return a = a - b; }

// Sums in a register: only the caller stores them. The order is x y z; where the original adds in another one the
// formula stands in place (the difference would show in one of about 2^29 roundings).
inline double dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double squared(const V3& a) { return a.z * a.z + a.y * a.y + a.x * a.x; }
inline V3 cross(const V3& a, const V3& b) {  // 0x1e2f10
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, b.y * a.x - b.x * a.y};
}

struct Q4 {
    f32 w = 1.0, x, y, z;

    constexpr Q4() = default;
    constexpr Q4(double a, double b, double c, double d) : w(a), x(b), y(c), z(d) {}
    constexpr Q4(const Quat& q) : w(q[0]), x(q[1]), y(q[2]), z(q[3]) {}
    constexpr operator Quat() const { return {w.value(), x.value(), y.value(), z.value()}; }
    f32& axis(int i) { return i == 0 ? x : i == 1 ? y : z; }
};

struct Axes {
    std::array<V3, 3> a{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}};

    V3& operator[](int i) { return a[static_cast<size_t>(i)]; }
    const V3& operator[](int i) const { return a[static_cast<size_t>(i)]; }
};

struct Pose {
    V3 position;
    Q4 turn;
};

struct AxesPlace {
    V3 position;
    Axes axes;
};

struct Motion {
    V3 linear, angular;
};

Q4 multiply(const Q4& a, const Q4& b);         // 0x1dffb0: first b, then a
V3 rotate(const Q4& q, const V3& v);           // 0x1e01e0
V3 rotateBack(const Q4& q, const V3& v);       // 0x1e02c0
V3 axisX(const Q4& q);                         // 0x1dfb40
V3 axisY(const Q4& q);                         // 0x1dfb90
V3 axisZ(const Q4& q);                         // 0x1dfbe0
Axes axesOf(const Q4& q);                      // 0x1e0730
Q4 turnOf(const Axes& m);                      // 0x1dfc50
void turnBy(Q4& q, const V3& step);            // 0x1e05a0: by a small turn given in the world
void turnByLocal(Q4& q, const V3& step);       // 0x1e04b0: by a small turn given in its own axes
void turnAbout(Q4& q, int axis, double angle); // 0x1e0820
inline SineCosine halfTurn(double angle) { return sineCosine(f32(angle) * 0.5); }
void turnAbout(Q4& q, int axis, const SineCosine& half);  // the same with the angle's halfTurn()
void turnAboutOutside(Q4& q, int axis, double angle);  // 0x1e08e0: the same about an axis of the world
void turnAbout(V3& v, int axis, double angle);  // 0x1e2ee0
Q4 turnFrom(const V3& turn);                   // 0x1e1190: axis times angle
V3 axisAngle(const Q4& q);                     // 0x1e1210: back from it, by the short way
Q4 turnFromTo(const Q4& from, const Q4& to);   // 0x1e0040: as seen from `from`
Q4 turnOver(const Q4& from, const Q4& to);     // 0x1e00d0: as seen from outside; `to` = it times `from`
Q4 between(const Q4& a, double t, const Q4& b);  // 0x1dfa10
// The smallest turn that brings an axis to `to`; 0x1e0e90, 0x1e0da0, 0x1e0cb0
Q4 bringX(const V3& to);
Q4 bringY(const V3& to);
Q4 bringZ(const V3& to);
Q4 bringXY(const V3& x, const V3& y);  // 0x1e1000 (axis x, then about it)
Q4 bringYZ(const V3& y, const V3& z);  // 0x1e1080
Q4 bringZX(const V3& z, const V3& x);  // 0x1e0f80
Q4 bringZThenX(const V3& z, const V3& x);  // 0x1e0fc0: z there, and x as near to that way as it goes
Q4 along(const V3& way);               // 0x1e0c50: x along it without leaning to a side
void rollUp(Q4& q, const V3& up);      // 0x1e10c0: about its own x, until z is as near to that way as it gets
// Axis times angle from one direction to another; gives back the angle. 0x1e0aa0
double turnBetween(const V3& from, const V3& to, V3& out);

Pose multiply(const Pose& a, const Pose& b);  // 0x1dc180
V3 point(const Pose& a, const V3& p);         // 0x1dc250
V3 pointBack(const Pose& a, const V3& p);     // 0x1dc2a0

V3 fromAxes(const Axes& m, const V3& v);                // 0x1e16f0
V3 intoAxes(const Axes& m, const V3& v);                // 0x1e1750
V3 point(const AxesPlace& a, const V3& p);              // 0x1e1810
V3 pointBack(const AxesPlace& a, const V3& p);          // 0x1e18e0
Axes multiplyBack(const Axes& m, const Axes& by);       // 0x1e19c0: the axes of `by` seen from m
Axes multiply(const Axes& m, const Axes& by);           // 0x1e1ad0
void normalize(V3& v);                                  // 0x1e2810: (0 0 1) when it has no length
f32 normalizeLength(V3& v);                             // 0x1e28f0: the same, and its length
void normalizeFlat(V3& v);                              // 0x1e3520: x and y, z gets 0; (0 1) when they have no length
void removeAlong(V3& v, const V3& axis);                // 0x1e2a70
V3 anyNormalTo(const V3& unit);                         // 0x1e2d80
void axesAboutZ(Axes& m);                               // 0x1dcda0: x and y from z
void straighten(Axes& m, int first, int second);        // 0x1df850
bool limitLength(V3& v, double most);                   // 0x1e3330
V3 between(const V3& a, double t, const V3& b);         // 0x54ad0
void wrapAngle(f32& angle);                             // 0x1df9b0
double angleBetween(double from, double to, double turn);  // 0x1af630: the short way round

// Those that the solver spends its time in
inline Q4 multiply(const Q4& a, const Q4& b) {
    Q4 o;
    o.w = b.w * a.w - (a.y * b.y + b.x * a.x + b.z * a.z);
    const V3 c = cross({a.x, a.y, a.z}, {b.x, b.y, b.z});
    o.x = b.w * a.x + b.x * a.w + c.x;
    o.y = b.y * a.w + a.y * b.w + c.y;
    o.z = b.w * a.z + b.z * a.w + c.z;
    return o;
}
inline V3 rotate(const Q4& q, const V3& v) {
    const f32 a = v.y * q.y + q.z * v.z + q.x * v.x;
    const f32 b = (v.z * q.y + v.x * q.w) - v.y * q.z;
    const f32 c = (v.y * q.w + q.z * v.x) - q.x * v.z;
    const f32 d = (q.w * v.z + v.y * q.x) - v.x * q.y;
    return {(a * q.x + b * q.w + d * q.y) - c * q.z, (b * q.z + c * q.w + a * q.y) - d * q.x,
            (c * q.x + a * q.z + d * q.w) - b * q.y};
}
inline V3 rotateBack(const Q4& q, const V3& v) {
    const f32 a = v.y * q.y + q.z * v.z + q.x * v.x;
    const f32 b = (v.z * q.y - v.x * q.w) - v.y * q.z;
    const f32 c = (q.z * v.x - v.y * q.w) - q.x * v.z;
    const f32 d = (v.y * q.x - q.w * v.z) - v.x * q.y;
    return {(d * q.y + (a * q.x - b * q.w)) - c * q.z, (b * q.z + (a * q.y - c * q.w)) - d * q.x,
            (c * q.x + (a * q.z - d * q.w)) - b * q.y};
}
inline V3 axisZ(const Q4& q) {
    const double a = q.w * q.y + q.x * q.z, b = q.z * q.y - q.x * q.w, c = (0.5 - q.y * q.y) - q.x * q.x;
    return {a + a, b + b, c + c};
}
inline Pose multiply(const Pose& a, const Pose& b) {
    Pose o;
    o.turn = multiply(a.turn, b.turn);
    o.position = rotate(a.turn, b.position) + a.position;
    return o;
}
inline V3 fromAxes(const Axes& m, const V3& v) {
    return {m[2].x * v.z + m[1].x * v.y + v.x * m[0].x, m[0].y * v.x + m[2].y * v.z + m[1].y * v.y,
            m[0].z * v.x + m[2].z * v.z + m[1].z * v.y};
}
inline V3 intoAxes(const Axes& m, const V3& v) {
    return {m[0].z * v.z + m[0].y * v.y + m[0].x * v.x, m[1].z * v.z + m[1].x * v.x + m[1].y * v.y,
            m[2].z * v.z + m[2].x * v.x + m[2].y * v.y};
}

}  // namespace rerun::physics
