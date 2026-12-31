#include "physics/solid.h"

#include <algorithm>
#include <cstring>

#include "physics/body.h"
#include "physics/four.h"
#include "physics/soft_body.h"

namespace rerun::physics {
namespace {

constexpr float kSlant = 0.70710677f;    // 0x27b554
constexpr float kDiagonal = 0.57735026f;  // 0x2c9e24

// 0x2c9e2c
const std::array<V3, Extent::kWays> kWay{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}, V3{kSlant, kSlant, 0}, V3{-kSlant, kSlant, 0}, V3{kSlant, 0, kSlant},
    V3{-kSlant, 0, kSlant}, V3{0, kSlant, kSlant}, V3{kDiagonal, kDiagonal, kDiagonal}, V3{-kDiagonal, -kDiagonal, kDiagonal},
    V3{-kDiagonal, kDiagonal, kDiagonal}, V3{kDiagonal, -kDiagonal, kDiagonal}};

// The way along which a and b are furthest apart; up: a lies beyond b
size_t furthest(const Extent& a, const Extent& b, bool& up, f32& gap) {
    size_t best = 0;
    gap = -65536.0;
    up = false;
    for (size_t i = 0; i < Extent::kWays; i++) {
        const double above = a.low[i] - b.high[i];
        const f32 below = b.low[i] - a.high[i];
        if (gap < above) gap = above, best = i, up = true;
        if (gap < below) gap = below, best = i, up = false;
    }
    return best;
}

}  // namespace

Parting parting(const Extent& from, const Extent& other) {
    bool up;
    f32 gap;
    const V3& way = kWay[furthest(from, other, up, gap)];
    return {up ? -way : way, gap};
}

Parting parting(const Extent& from, const Extent& other, V3& point) {
    bool up;
    f32 gap;
    const size_t i = furthest(from, other, up, gap);
    const V3& way = kWay[i];
    const double edge = up ? from.low[i] - gap * 0.5 : gap * 0.5 + from.high[i];
    const double x = (from.high[0] + from.low[0]) * 0.5, z = (from.high[2] + from.low[2]) * 0.5;
    const f32 y = (from.high[1] + from.low[1]) * 0.5;
    const double by = edge - (z * way.z + y * way.y + x * way.x);
    point = {f32(way.x * by) + x, f32(way.y * by) + y, f32(way.z * by) + f32(z)};
    return {up ? -way : way, gap};
}

// The first point goes through the x87, the others through single floats
void Extent::start(const V3& p) {
    const double x = p.x, y = p.y, z = p.z;
    const double ys = y * kSlant, xs = x * kSlant, zs = z * kSlant;
    const f32 zStored = zs;
    const double xd = x * kDiagonal, yd = y * kDiagonal, zd = z * kDiagonal;
    low = {x, y, z, ys + xs, ys - xs, zs + xs, zStored - xs, ys + zStored, (z + y + x) * kDiagonal, zd - (yd + xd), ((z - x) + y) * kDiagonal, (xd - yd) + zd};
    high = low;
}

// Compared as single floats, which says the same as doubles do: so the compiler takes four at a time
void Extent::take(const std::array<f32, kWays>& l, const std::array<f32, kWays>& h) {
    for (size_t i = 0; i < kWays; i++) {
        const float a = low[i].value(), b = l[i].value();
        low[i] = a < b ? a : b;
    }
    for (size_t i = 0; i < kWays; i++) {
        const float a = high[i].value(), b = h[i].value();
        high[i] = a > b ? a : b;
    }
}

void Extent::grow(const V3& p) {
    const f32 xs = p.x * kSlant, ys = p.y * kSlant, zs = p.z * kSlant;
    const f32 xd = p.x * kDiagonal, yd = p.y * kDiagonal, zd = p.z * kDiagonal;
    const f32 up = zd + yd, down = zd - yd;
    const std::array<f32, kWays> now{p.x, p.y, p.z, xs + ys, ys - xs, xs + zs, zs - xs, ys + zs, up + xd, down - xd, up - xd, down + xd};
    take(now, now);
}

void Extent::grow(const Extent& e) { take(e.low, e.high); }

void Extent::widen(double by) {
    for (f32& l : low) l -= by;
    for (f32& h : high) h += by;
}

bool Extent::inside(const Extent& e) const {
    for (size_t i = 0; i < kWays; i++)
        if (low[i] < e.low[i] || e.high[i] < high[i]) return false;
    return true;
}

bool Extent::holds(const V3& p) const {
    Extent at;
    at.start(p);
    // Two of the sums are made in another order than in start(), which no f32 shows here but at the very edge
    for (size_t i = 0; i < kWays; i++)
        if (at.low[i] <= low[i] || high[i] <= at.low[i]) return false;
    return true;
}

std::span<const V3> spanOf(const Shape& shape, std::array<V3, 6>& out) {
    if (shape.kind != ShapeKind::Line) return shape.points;
    const V3 &middle = shape.points[0], &half = shape.points[1];
    if (std::fabs(static_cast<double>(shape.lineRadius)) <= 0.125) {  // 0x1c3250
        out[0] = middle - half, out[1] = middle + half;
        return {out.data(), 2};
    }
    // A prism of three sides at each end, turned against each other
    V3 along = half;
    normalize(along);
    const V3 side = anyNormalTo(along), up = cross(along, side);
    const V3 end = middle - half;
    const double r = shape.lineRadius, less = r * 0.5, wide = r * 0.8666f;
    const double ux = up.x * r;
    const f32 uy = up.y * r, uz = up.z * r;
    const V3 lower{up.x * less, up.y * less, up.z * less}, out1{side.x * wide, side.y * wide, side.z * wide};
    const double bx = end.x - lower.x, by = end.y - lower.y, bz = end.z - lower.z;
    const V3 b{bx, by, bz};
    const double tx = lower.x + end.x, ty = lower.y + end.y, tz = lower.z + end.z;
    const V3 t{tx, ty, tz};
    out[0] = {end.x + ux, uy + end.y, uz + end.z};
    out[1] = {b.x - out1.x, b.y - out1.y, bz - out1.z};
    out[2] = {b.x + out1.x, b.y + out1.y, b.z + out1.z};
    out[3] = {end.x - ux, end.y - uy, end.z - uz};
    out[4] = {t.x - out1.x, t.y - out1.y, tz - out1.z};
    out[5] = {t.x + out1.x, t.y + out1.y, t.z + out1.z};
    return out;
}

// The first point starts it, the others go through single floats as in grow(), four at a time
void Solid::ball() {
    // A box is needed even when nothing comes near (sensors, waking, damage).
    // Take its corners in the same order as measure(), including signed zeros.
    std::array<Four, 3> low, high;
    for (int i = 0; i < 3; i++) low[i] = high[i] = Four{} + points.front()[i].value();
    for (size_t i = 1; i < points.size(); i += 4) {
        const FourV3 p(&points[i], points.size() - i);
        low[0] = least(low[0], p.x), low[1] = least(low[1], p.y), low[2] = least(low[2], p.z);
        high[0] = most(high[0], p.x), high[1] = most(high[1], p.y), high[2] = most(high[2], p.z);
    }
    V3 centre, half, lo, hi;
    for (int i = 0; i < 3; i++) {
        lo[i] = std::min({low[i][0], low[i][1], low[i][2], low[i][3]});
        hi[i] = std::max({high[i][0], high[i][1], high[i][2], high[i][3]});
        half[i] = (hi[i] - lo[i]) * 0.5;
        centre[i] = (hi[i] + lo[i]) * 0.5;
    }
    // Include rounding of the centre, products and diagonal sums, even near cancellation.
    const double radius = std::sqrt(squared(half));
    const double pad = (1 + radius + std::abs(centre.x) + std::abs(centre.y) + std::abs(centre.z)) * 0x1p-18;
    extent.start(centre);
    extent.widen(radius + pad + margin);
    for (int i = 0; i < 3; i++) extent.low[i] = lo[i] - margin, extent.high[i] = hi[i] + margin;
    deferred_ = true;
}

void Solid::measure() {
    deferred_ = false;
    if (points.empty()) return extent.widen(margin);
    extent.start(points[0]);
    std::array<Four, Extent::kWays> low, high;
    for (size_t i = 0; i < Extent::kWays; i++) low[i] = high[i] = Four{} + extent.low[i].value();
    constexpr double slant = kSlant, diagonal = kDiagonal;
    for (size_t i = 1; i < points.size(); i += 4) {
        const FourV3 p(&points[i], points.size() - i);
        const FourD x = wide(p.x), y = wide(p.y), z = wide(p.z);
        const FourD xs = wide(stored(x * slant)), ys = wide(stored(y * slant)), zs = wide(stored(z * slant));
        const FourD xd = wide(stored(x * diagonal)), yd = wide(stored(y * diagonal)), zd = wide(stored(z * diagonal));
        const FourD up = wide(stored(zd + yd)), down = wide(stored(zd - yd));
        const auto take = [&](size_t way, const Four& at) { low[way] = least(low[way], at), high[way] = most(high[way], at); };
        take(0, p.x), take(1, p.y), take(2, p.z), take(3, stored(xs + ys)), take(4, stored(ys - xs)), take(5, stored(xs + zs)), take(6, stored(zs - xs));
        take(7, stored(ys + zs)), take(8, stored(up + xd)), take(9, stored(down - xd)), take(10, stored(up - xd)), take(11, stored(down + xd));
    }
    for (size_t i = 0; i < Extent::kWays; i++) {
        extent.low[i] = std::min({low[i][0], low[i][1], low[i][2], low[i][3]});
        extent.high[i] = std::max({high[i][0], high[i][1], high[i][2], high[i][3]});
    }
    extent.widen(margin);
}

bool Solid::Made::same(const Frame& of, double wanted) const {
    return still == of.still && ahead == wanted && !std::memcmp(&pose, &of.pose, sizeof pose) && !std::memcmp(&speed, &of.speed, sizeof speed);
}

void Solid::refresh(uint8_t c, double ahead, bool defer) {
    contactClass = c;
    const bool bends = shape->flags & Shape::kBends;
    if (known_ && !bends && made_.same(*frame, ahead)) {
        if (deferred_ && !defer) measure();
        return;
    }
    made_ = {frame->pose, frame->speed, ahead, frame->still}, known_ = !bends;
    std::array<V3, 6> room;
    const std::span<const V3> span = spanOf(*shape, room);
    const Pose& pose = frame->pose;
    const V3 &v = frame->speed.linear, &w = frame->speed.angular;
    const Axes axes = axesOf(pose.turn);
    const std::array<double, 3> m[3] = {{axes[0].x, axes[0].y, axes[0].z}, {axes[1].x, axes[1].y, axes[1].z}, {axes[2].x, axes[2].y, axes[2].z}};
    const double atX = pose.position.x, atY = pose.position.y, atZ = pose.position.z;
    margin = shape->radius;
    const size_t n = span.size();
    if (bends) {
        const SoftMotion motion = softMotion(*frame);
        moves = true;
        points.clear();
        for (const V3& p : span) {
            const V3 now = evaluate(motion.form, motion.places, p), speed = evaluate(motion.form, motion.speeds, p);
            points.push_back(now);
            points.push_back({speed.x * ahead + now.x, f32(speed.y * ahead) + now.y, f32(speed.z * ahead) + now.z});
        }
        softBall(*frame, {}, margin);
        if (margin < 0.125) margin = 0.125;
    } else if (!frame->still && v.z * v.z + v.y * v.y + v.x * v.x + (w.z * w.z + w.y * w.y + w.x * w.x) * 4.0 > 9.0) {
        const double wayX = f32(v.x * ahead), wayY = f32(v.y * ahead), wayZ = f32(v.z * ahead);
        const double turnX = f32(w.x * ahead), turnY = f32(w.y * ahead), turnZ = f32(w.z * ahead);
        moves = true;
        points.resize(2 * n);
        for (size_t i = 0; i < n; i += 4) {
            const FourV3 p(&span[i], n - i);
            const FourD px = wide(p.x), py = wide(p.y), pz = wide(p.z);
            const FourD armX = wide(stored(m[2][0] * pz + m[1][0] * py + px * m[0][0])), armY = wide(stored(m[0][1] * px + m[2][1] * pz + m[1][1] * py)),
                        armZ = wide(stored(m[0][2] * px + m[2][2] * pz + m[1][2] * py));  // fromAxes()
            const FourD x = armX + atX, y = armY + atY;
            const Four z = stored(armZ + atZ);
            const FourV3 now(stored(x), stored(y), z);
            const FourD movedX = wide(stored(x + wayX)), movedY = wide(stored(y + wayY)), movedZ = wide(stored(wide(z) + wayZ));
            const FourD roundX = wide(stored(turnY * armZ - turnZ * armY)), roundY = wide(stored(turnZ * armX - turnX * armZ)),
                        roundZ = wide(stored(armY * turnX - armX * turnY));  // cross()
            const FourV3 later(stored(movedX + roundX), stored(movedY + roundY), stored(movedZ + roundZ));
            for (size_t k = 0; k < std::min<size_t>(4, n - i); k++) points[2 * (i + k)] = now[k], points[2 * (i + k) + 1] = later[k];
        }
    } else {
        moves = false;
        points.resize(n);
        for (size_t i = 0; i < n; i += 4) {  // point()
            const FourV3 p(&span[i], n - i);
            const FourD px = wide(p.x), py = wide(p.y), pz = wide(p.z);
            const FourV3 now(stored(m[0][0] * px + m[2][0] * pz + m[1][0] * py + atX), stored(m[0][1] * px + m[2][1] * pz + m[1][1] * py + atY),
                             stored(m[0][2] * px + m[2][2] * pz + m[1][2] * py + atZ));
            for (size_t k = 0; k < std::min<size_t>(4, n - i); k++) points[i + k] = now[k];
        }
    }
    if (defer && points.size() >= 32) ball();
    else measure();
}

void Solid::from(const Solid& other, double time) {
    frame = nullptr;
    deferred_ = false;
    shape = other.shape;
    margin = other.margin;
    contactClass = other.contactClass;
    if (!other.moves) {
        points = other.points;
        if (other.deferred_) measure();
        else extent = other.extent;
        moves = false;
        return;
    }
    points.clear();
    moves = time != 0;
    for (size_t i = 0; i + 1 < other.points.size(); i += 2) {
        const V3 &a = other.points[i], &b = other.points[i + 1];
        points.push_back(a);
        if (moves) points.push_back({f32((b.x - a.x) * time) + a.x, f32((b.y - a.y) * time) + a.y, f32(b.z - a.z) * time + a.z});
    }
    measure();
}

}  // namespace rerun::physics
