#include "physics/space.h"

namespace rerun::physics {
namespace {
constexpr double kTwoPi = 6.2831855f;
constexpr double kPi = 3.1415927f;

// What the three "bring" functions share: the turn about n by the angle between a unit axis and v
Q4 bring(double nx, double ny, double nz, double length, double along, const Q4& opposite) {
    const double angle = arcTangent(length, along);
    Q4 q;
    const SineCosine half = sineCosine(angle * 0.5);
    q.w = half.cosine;
    if (length > 0) {
        const double s = half.sine / length;
        q.x = nx * s;
        q.y = ny * s;
        q.z = nz * s;
        return q;
    }
    return along > 0 ? Q4{} : opposite;
}
}  // namespace




V3 axisX(const Q4& q) {
    const double a = (0.5 - q.y * q.y) - q.z * q.z, b = q.x * q.y + q.z * q.w, c = q.z * q.x - q.w * q.y;
    return {a + a, b + b, c + c};
}
V3 axisY(const Q4& q) {
    const double a = q.x * q.y - q.w * q.z, b = (0.5 - q.x * q.x) - q.z * q.z, c = q.x * q.w + q.z * q.y;
    return {a + a, b + b, c + c};
}

Axes axesOf(const Q4& q) {
    const double wx = q.w * q.x, wy = q.y * q.w, wz = q.z * q.w, xy = q.y * q.x;
    const f32 xx = q.x * q.x, xz = q.z * q.x, yz = q.z * q.y, zz = q.z * q.z;
    const f32 y = 0.5 - q.y * q.y;
    const auto twice = [](double v) { return v + v; };
    Axes m;
    m[0] = {twice(y - zz), twice(xy + wz), twice(xz - wy)};
    m[1] = {twice(xy - wz), twice((0.5 - xx) - zz), twice(yz + wx)};
    m[2] = {twice(xz + wy), twice(yz - wx), twice(y - xx)};
    return m;
}

Q4 turnOf(const Axes& m) {
    const f32 xx = m[0].x, yy = m[1].y, zz = m[2].z;
    const double sum = yy + zz, trace = sum + xx;
    if (trace >= 0) {
        const double r = std::sqrt(trace + 1.0);
        const f32 s = 0.5 / r;
        return {r * 0.5, (m[1].z - m[2].y) * s, (m[2].x - m[0].z) * s, (m[0].y - m[1].x) * s};
    }
    if (xx > yy && xx > zz) {
        const double r = std::sqrt((xx - f32(sum)) + 1.0);
        const f32 s = 0.5 / r;
        return {(m[1].z - m[2].y) * s, r * 0.5, (m[1].x + m[0].y) * s, (m[2].x + m[0].z) * s};
    }
    if (yy > zz) {
        const double r = std::sqrt((yy - (xx + zz)) + 1.0);
        const f32 s = 0.5 / r;
        return {(m[2].x - m[0].z) * s, (m[1].x + m[0].y) * s, r * 0.5, (m[2].y + m[1].z) * s};
    }
    const double r = std::sqrt((zz - (yy + xx)) + 1.0);
    const f32 s = 0.5 / r;
    return {(m[0].y - m[1].x) * s, (m[2].x + m[0].z) * s, (m[2].y + m[1].z) * s, r * 0.5};
}

namespace {
void turnSmall(Q4& q, const V3& step, double side) {
    const f32 a = step.x * 0.5, b = step.y * 0.5, c = step.z * 0.5;
    const f32 w = q.w, x = q.x, y = q.y;
    q.w = w - (c * q.z + b * q.y + a * q.x);
    q.x = (a * w + x) + side * (b * q.z - c * y);
    q.y = (b * w + y) + side * (c * x - a * q.z);
    const double z = (c * w + q.z) + side * (a * y - b * x);
    q.z = z;
    const double n = 1.0 / std::sqrt(((z * z + q.y * q.y) + q.x * q.x) + q.w * q.w);
    q.w *= n;
    q.x *= n;
    q.y *= n;
    q.z *= n;
}
}  // namespace

void turnBy(Q4& q, const V3& step) { turnSmall(q, step, 1); }
void turnByLocal(Q4& q, const V3& step) { turnSmall(q, step, -1); }

namespace {
void turnOnce(Q4& q, int axis, const SineCosine& half, bool outside) {
    const f32 c = half.cosine;
    const double wide = half.sine;
    const f32 s = wide, w = q.w, along = q.axis(axis);
    V3 u;
    u[axis] = s;
    const V3 v{q.x, q.y, q.z}, n = outside ? cross(u, v) : cross(v, u);
    V3 o{c * v.x + n.x, c * v.y + n.y, c * v.z + n.z};
    q.w = c * w - wide * along;
    o[axis] = s * w + o[axis];
    q.x = o.x;
    q.y = o.y;
    q.z = o.z;
}
}  // namespace

void turnAbout(Q4& q, int axis, double angle) { turnOnce(q, axis, halfTurn(angle), false); }
void turnAbout(Q4& q, int axis, const SineCosine& half) { turnOnce(q, axis, half, false); }
void turnAboutOutside(Q4& q, int axis, double angle) { turnOnce(q, axis, halfTurn(angle), true); }

void turnAbout(V3& v, int axis, double angle) {
    const SineCosine by = sineCosine(f32(angle));
    const f32 s = by.sine, c = by.cosine;
    f32 &a = v[(axis + 1) % 3], &b = v[(axis + 2) % 3];
    const f32 before = a;
    a = c * before - s * b;
    b = c * b + before * s;
}

Q4 turnFrom(const V3& turn) {
    const f32 angle = std::sqrt(squared(turn));
    if (angle == 0) return {};
    const SineCosine half = sineCosine(angle * 0.5);
    const double s = half.sine / angle;
    return {half.cosine, s * turn.x, s * turn.y, s * turn.z};
}

V3 axisAngle(const Q4& q) {
    const double length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (length == 0) return {};
    double angle = arcTangent(length, q.w);
    angle = angle + angle;
    if (q.w < 0) angle = angle - 6.2831854820251465;  // twice the float nearest to pi
    const double s = angle / length;
    return {q.x * s, q.y * s, s * q.z};
}

Q4 turnFromTo(const Q4& from, const Q4& to) {
    const V3 c = cross({from.x, from.y, from.z}, {to.x, to.y, to.z});
    return {from.z * to.z + from.x * to.x + from.y * to.y + to.w * from.w, (from.w * to.x - from.x * to.w) - c.x, (from.w * to.y - from.y * to.w) - c.y,
            (to.z * from.w - to.w * from.z) - c.z};
}

Q4 turnOver(const Q4& from, const Q4& to) {
    const V3 c = cross({to.x, to.y, to.z}, {from.x, from.y, from.z});
    return {to.z * from.z + to.x * from.x + to.y * from.y + from.w * to.w, (to.x * from.w - to.w * from.x) - c.x, (to.y * from.w - to.w * from.y) - c.y,
            (from.w * to.z - from.z * to.w) - c.z};
}

Q4 between(const Q4& a, double t, const Q4& b) {
    double together = a.y * b.y + a.x * b.x + b.z * a.z + a.w * b.w;
    double side = 1.0;
    if (together < 0) together = -together, side = -1.0;
    if (!(together < 0.99609375)) return b;  // as near as that it jumps
    const double angle = arcTangent(std::sqrt((1.0 + together) * (1.0 - together)), together);
    const double whole = 1.0 / sine(angle);
    const double one = sine((1.0 - t) * angle) * whole, two = sine(t * angle) * side * whole;
    return {a.w * one + b.w * two, a.x * one + b.x * two, a.y * one + b.y * two, b.z * two + a.z * one};
}

Q4 bringZ(const V3& to) {
    const f32 x = to.z * 0.0 - to.y;
    const double y = to.x - to.z * 0.0, z = to.y * 0.0 - to.x * 0.0;
    return bring(x, y, z, std::sqrt(z * z + y * y + x * x), to.z, {0, 1, 0, 0});
}
Q4 bringY(const V3& to) {
    const f32 x = to.z - to.y * 0.0, y = to.x * 0.0 - to.z * 0.0;
    const double z = to.y * 0.0 - to.x;
    return bring(x, y, z, std::sqrt(z * z + y * y + x * x), to.y, {0, 0, 0, 1});
}
Q4 bringX(const V3& to) {
    const double x = to.z * 0.0 - to.y * 0.0, z = to.y - to.x * 0.0;
    const f32 y = to.x * 0.0 - to.z;
    return bring(x, y, z, std::sqrt(z * z + y * y + x * x), to.x, {0, 0, 0, 1});
}
Q4 along(const V3& way) {
    const double heading = arcTangent(way.y, way.x);
    const SineCosine half = sineCosine(heading * 0.5);
    Q4 out(half.cosine, 0, 0, half.sine);
    turnAbout(out, 1, static_cast<float>(-arcTangent(way.z, std::sqrt(way.y * way.y + way.x * way.x))));
    return out;
}

Q4 bringZX(const V3& z, const V3& x) {
    Q4 q = bringZ(z);
    const V3 v = rotateBack(q, x);
    turnAbout(q, 2, arcTangent(-v.x, v.y));
    return q;
}
Q4 bringZThenX(const V3& z, const V3& x) {
    Q4 q = bringZ(z);
    const V3 v = rotateBack(q, x);
    turnAbout(q, 2, arcTangent(v.y, v.x));
    return q;
}
Q4 bringXY(const V3& x, const V3& y) {
    Q4 q = bringX(x);
    const V3 v = rotateBack(q, y);
    turnAbout(q, 0, arcTangent(-v.y, v.z));
    return q;
}
void rollUp(Q4& q, const V3& up) {
    const V3 v = rotateBack(q, up);
    turnAbout(q, 0, arcTangent(-v.y, v.z));
}
Q4 bringYZ(const V3& y, const V3& z) {
    Q4 q = bringY(y);
    const V3 v = rotateBack(q, z);
    turnAbout(q, 1, arcTangent(-v.z, v.x));
    return q;
}

double turnBetween(const V3& from, const V3& to, V3& out) {
    const V3 n = cross(from, to);
    const f32 length = std::sqrt(n.z * n.z + n.x * n.x + n.y * n.y);
    const double along = from.x * to.x + from.y * to.y + from.z * to.z;
    if (length != 0) {
        const double angle = arcTangent(length, along);
        const f32 s = angle / length;
        out = n * s;
        return angle;
    }
    if (along >= 0) {
        out = {};
        return 0;
    }
    out = {0, 0, kPi};
    return kPi;
}

V3 point(const Pose& a, const V3& p) { return rotate(a.turn, p) + a.position; }
V3 pointBack(const Pose& a, const V3& p) { return rotateBack(a.turn, p - a.position); }
V3 pointBack(const AxesPlace& a, const V3& p) {
    const Axes& m = a.axes;
    const double x0 = p.x - a.position.x, z = p.z - a.position.z;  // the first of them goes on unrounded
    const f32 x = x0, y = p.y - a.position.y;
    return {x0 * m[0].x + y * m[0].y + z * m[0].z, x * m[1].x + y * m[1].y + z * m[1].z, x * m[2].x + y * m[2].y + z * m[2].z};
}

V3 point(const AxesPlace& a, const V3& p) {
    const Axes& m = a.axes;
    return {m[0].x * p.x + m[2].x * p.z + m[1].x * p.y + a.position.x, m[0].y * p.x + m[2].y * p.z + m[1].y * p.y + a.position.y,
            m[0].z * p.x + m[2].z * p.z + m[1].z * p.y + a.position.z};
}
Axes multiplyBack(const Axes& m, const Axes& by) {
    Axes o;
    for (int i = 0; i < 3; i++) o[i] = intoAxes(m, by[i]);
    return o;
}
Axes multiply(const Axes& m, const Axes& by) {
    Axes o;
    for (int i = 0; i < 3; i++) o[i] = fromAxes(m, by[i]);
    return o;
}

f32 normalizeLength(V3& v) {
    const f32 l = std::sqrt(squared(v));
    normalize(v);
    return l;
}

void normalize(V3& v) {
    const double l = std::sqrt(squared(v));
    if (l > 0)
        v = v * (1.0 / l);
    else
        v = {0, 0, 1};
}

void normalizeFlat(V3& v) {
    const double l2 = v.x * v.x + v.y * v.y;
    if (l2 == 0) {
        v = {0, 1, 0};
        return;
    }
    const double by = 1.0 / std::sqrt(l2);
    v = {v.x * by, v.y * by, 0};
}

void removeAlong(V3& v, const V3& axis) {
    const double d = axis.y * v.y + axis.x * v.x + v.z * axis.z;
    v = {v.x - d * axis.x, v.y - d * axis.y, v.z - d * axis.z};
}

V3 anyNormalTo(const V3& u) {
    const bool useY = std::fabs(u.y) <= double{0.95f};
    const double along = useY ? u.y : u.x;
    const f32 a = useY ? along * u.x : along * u.x - 1.0, b = useY ? along * u.y - 1.0 : along * u.y;
    const double c = along * u.z;
    const f32 c32 = c;
    const double s = (useY ? -1.0 : 1.0) / std::sqrt((c * c32 + b * b) + a * a);
    const f32 s32 = s;
    return {s * a, s32 * b, s32 * c32};
}

void axesAboutZ(Axes& m) {
    m[1] = anyNormalTo(m[2]);
    m[0] = cross(m[1], m[2]);
}

void straighten(Axes& m, int first, int second) {
    V3& a = m[first];
    V3& b = m[second];
    normalize(a);
    const int third = 3 - first - second;
    removeAlong(b, a);
    const double l = std::sqrt(squared(b));
    if (l <= 0)
        b = anyNormalTo(a);
    else
        b = b * (1.0 / l);
    m[third] = cross(a, b);
    if ((second - first + 3) % 3 != 1) m[third] = -m[third];
}

bool limitLength(V3& v, double most) {
    const double l = squared(v);
    if (l <= most * most) return false;
    v = v * (most / std::sqrt(l));
    return true;
}

V3 between(const V3& a, double t, const V3& b) {
    const f32 x = (b.x - a.x) * t, y = (b.y - a.y) * t, z = b.z - a.z;
    return {x + a.x, y + a.y, z * t + a.z};
}

void wrapAngle(f32& angle) { angle = angle - toNearest(angle * double{0.15915494f}) * kTwoPi; }

double angleBetween(double from, double to, double turn) {
    const double d = to - from;
    if (std::fabs(d) < turn * 0.5) return d;
    return d > 0 ? d - turn : d + turn;
}

}  // namespace rerun::physics
