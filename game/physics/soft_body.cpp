#include "physics/soft_body.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "physics/body.h"
#include "pita/pack.h"

namespace rerun::physics {
namespace {

constexpr float k577 = 0.577f, k707 = 0.707f, k325 = 0.325f;

// The points of each form in a box from -1 to 1: along the axis, then along the next two (0x281d54)
const V3 kStraight[] = {{-1, -1, 0}, {-1, 1, 0}, {1, 0, -1}, {1, 0, 1}};  // 0x281088
const V3 kCurved[] = {{-1, -1, -1}, {-1, 1, -1}, {-1, 0, 1}, {0, 0, 0}, {1, -1, -1}, {1, 1, -1}, {1, 0, 1}};  // 0x2810b8
const V3 kCubic[] = {{-1, -1, -1}, {-1, 1, -1}, {-1, 0, 1}, {-k325, 0, 0}, {k325, 0, 0}, {1, -1, -1}, {1, 1, -1}, {1, 0, 1}};  // 0x281110
const V3 kSheet[] = {{-1, -1, 0}, {-1, 0, 0}, {-1, 1, 0}, {0, -1, 0}, {0, 0, 0}, {0, 1, 0}, {1, -1, 0}, {1, 0, 0}, {1, 1, 0}, {0, 0, 1}};  // 0x2811d0
const V3 kTube[] = {{-1, -1, -1}, {-1, 1, -1}, {-1, 0, 1}, {0, -1, -1}, {0, 1, -1}, {0, 0, 1}, {1, -1, -1}, {1, 1, -1}, {1, 0, 1}};  // 0x2819b8
const V3 kBeam[] = {{-1, -1, -1}, {-1, 1, -1}, {-1, -1, 1}, {-1, 1, 1}, {0, -1, -1}, {0, 1, -1},
                    {0, -1, 1},   {0, 1, 1},   {1, -1, -1}, {1, 1, -1}, {1, -1, 1},  {1, 1, 1}};  // 0x281ab8

// 0x281320: every corner, edge, side and the middle, the last axis outermost; 0x281c08: the same drawn in to a ball
std::array<V3, 27> blockPoints(bool round) {
    std::array<V3, 27> out;
    size_t n = 0;
    for (int w = -1; w <= 1; w++)
        for (int u = -1; u <= 1; u++)
            for (int v = -1; v <= 1; v++) {
                const int away = std::abs(u) + std::abs(v) + std::abs(w);
                const double size = !round || away < 2 ? 1.0 : away == 2 ? k707 : k577;
                out[n++] = {u * size, v * size, w * size};
            }
    return out;
}
const std::array<V3, 27> kBlock = blockPoints(false), kRoundBlock = blockPoints(true);

std::span<const V3> standardPoints(uint8_t kind) {
    switch (kind) {
        case SoftForm::Straight: return kStraight;
        case SoftForm::Curved: return kCurved;
        case SoftForm::Cubic: return kCubic;
        case SoftForm::Sheet: return kSheet;
        case SoftForm::Block: return kBlock;
        case SoftForm::Tube: return kTube;
        case SoftForm::Beam: return kBeam;
        case SoftForm::RoundBlock: return kRoundBlock;
        default: return {};
    }
}

struct Order {
    int u, v, w;
};
Order orderOf(uint8_t axis) { return {axis, (axis + 1) % 3, (axis + 2) % 3}; }  // 0x280554, 0x280558

// What each coefficient is multiplied with at a place (the functions at 0x281d54)
void weights(SoftForm form, const V3& p, f32* out) {
    const Order o = orderOf(form.axis);
    const f32 u = p[o.u], v = p[o.v], w = p[o.w];
    const f32 uu = u * u, vv = v * v;
    switch (form.kind) {
        case SoftForm::Straight:  // 0x1b59b0
            out[0] = 1, out[1] = u, out[2] = v, out[3] = w;
            return;
        case SoftForm::Curved:  // 0x1b59f0
        case SoftForm::Cubic:   // 0x1b5a50
            out[0] = 1, out[1] = u, out[2] = v, out[3] = w;
            out[4] = uu, out[5] = v * u, out[6] = w * u;
            if (form.kind == SoftForm::Cubic) out[7] = uu * u;
            return;
        case SoftForm::Sheet:  // 0x1b5b00
            out[0] = 1, out[1] = u, out[2] = v, out[3] = w;
            out[4] = uu, out[5] = vv, out[6] = v * u;
            out[7] = uu * v, out[8] = vv * u, out[9] = vv * uu;
            return;
        case SoftForm::Block:  // 0x1b5c10
        case SoftForm::RoundBlock: {
            const f32 ofU[3] = {1, u, uu}, ofV[3] = {1, v, vv};
            for (const f32& a : ofU)
                for (const f32& b : ofV) {
                    *out++ = a * b;
                    *out++ = a * b * w;
                    *out++ = a * b * (w * w);
                }
            return;
        }
        case SoftForm::Tube:  // 0x1b5ee0
            out[0] = 1, out[1] = v, out[2] = w;
            out[3] = u, out[4] = v * u, out[5] = w * u;
            out[6] = uu, out[7] = uu * v, out[8] = uu * w;
            return;
        case SoftForm::Beam: {  // 0x1b6010
            const f32 wv = w * v;
            out[0] = 1, out[1] = v, out[2] = w, out[3] = wv;
            out[4] = u, out[5] = v * u, out[6] = w * u, out[7] = wv * u;
            out[8] = uu, out[9] = uu * v, out[10] = uu * w, out[11] = wv * uu;
            return;
        }
    }
}

// 0x1b6650: a form's points in a box
std::vector<V3> pointsIn(SoftForm form, const V3& centre, const V3& half) {
    const Order o = orderOf(form.axis);
    std::vector<V3> out;
    for (const V3& s : standardPoints(form.kind)) {
        V3 p;
        p[o.u] = s.x * half[o.u] + centre[o.u];
        p[o.v] = s.y * half[o.v] + centre[o.v];
        p[o.w] = s.z * half[o.w] + centre[o.w];
        out.push_back(p);
    }
    return out;
}

// 0x1eaca0: Gauss and Jordan, the largest number of a column first. `a` is lost.
std::vector<f32> inverted(std::vector<f32>& a, size_t n) {
    std::vector<f32> out(n * n);
    for (size_t i = 0; i < n; i++) out[i * n + i] = 1;
    const auto swap = [n](std::vector<f32>& m, size_t i, size_t k) { std::swap_ranges(&m[i * n], &m[i * n] + n, &m[k * n]); };
    for (size_t col = 0; col < n; col++) {
        size_t best = col;
        for (size_t row = col + 1; row < n; row++)
            if (std::abs(a[row * n + col]) > std::abs(a[best * n + col])) best = row;
        if (best != col) swap(a, best, col), swap(out, best, col);
        if (a[col * n + col] == 0) throw std::runtime_error("the points of a soft body lie in one plane");
        const f32 scale = 1.0 / a[col * n + col];
        for (size_t i = 0; i < n; i++) out[col * n + i] *= scale, a[col * n + i] *= scale;
        for (size_t row = 0; row < n; row++) {
            if (row == col) continue;
            const f32 times = a[row * n + col];
            for (size_t i = 0; i < n; i++) {
                out[row * n + i] = out[row * n + i] - times * out[col * n + i];
                a[row * n + i] = a[row * n + i] - times * a[col * n + i];
            }
        }
    }
    return out;
}

// From points to coefficients: the matrix belongs to the points at rest (0x1b68e0)
std::vector<f32> matrixOf(SoftForm form, const std::vector<V3>& rest) {
    const size_t n = rest.size();
    std::vector<f32> rows(n * n);
    for (size_t i = 0; i < n; i++) weights(form, rest[i], &rows[i * n]);
    return inverted(rows, n);
}

// 0x199c70 has a sum of its own for each number where there are 4 or 7 points: the points in the order in which it adds them. Much
// cancels out here, so one coefficient in a hundred shows the order. All others add one after the other in memory.
template <size_t... Indices>
f32 sum(const V3* p, const f32* m, f32 V3::*axis) {
    return (0.0 + ... + (p[Indices].*axis * m[Indices]));
}

void coefficientsOf(const std::vector<f32>& matrix, std::span<const V3> points, std::span<V3> out) {
    const size_t n = points.size();
    const V3* p = points.data();
    const f32* m = matrix.data();
    if (n == 4) {
        out[0] = {sum<3, 0, 2, 1>(p, m, &V3::x), sum<3, 0, 1, 2>(p, m, &V3::y), sum<1, 0, 3, 2>(p, m, &V3::z)};
        m += 4;
        out[1] = {sum<1, 3, 0, 2>(p, m, &V3::x), sum<1, 0, 3, 2>(p, m, &V3::y), sum<0, 3, 2, 1>(p, m, &V3::z)};
        m += 4;
        out[2] = {sum<3, 2, 1, 0>(p, m, &V3::x), sum<3, 2, 1, 0>(p, m, &V3::y), sum<1, 0, 3, 2>(p, m, &V3::z)};
        m += 4;
        out[3] = {sum<1, 3, 0, 2>(p, m, &V3::x), sum<1, 3, 2, 0>(p, m, &V3::y), sum<0, 3, 2, 1>(p, m, &V3::z)};
        return;
    }
    if (n == 7) {
        out[0] = {sum<5, 3, 4, 0, 6, 2, 1>(p, m, &V3::x), sum<3, 0, 5, 4, 6, 1, 2>(p, m, &V3::y), sum<1, 0, 5, 3, 4, 6, 2>(p, m, &V3::z)};
        m += 7;
        out[1] = {sum<6, 3, 0, 1, 5, 4, 2>(p, m, &V3::x), sum<3, 0, 5, 6, 1, 4, 2>(p, m, &V3::y), sum<5, 6, 2, 4, 1, 0, 3>(p, m, &V3::z)};
        m += 7;
        out[2] = {sum<2, 0, 4, 6, 5, 3, 1>(p, m, &V3::x), sum<0, 6, 5, 3, 2, 1, 4>(p, m, &V3::y), sum<3, 2, 1, 6, 5, 4, 0>(p, m, &V3::z)};
        for (size_t k = 3; k < 7; k++) {
            m += 7;
            out[k] = {sum<4, 3, 6, 5, 1, 0, 2>(p, m, &V3::x), sum<3, 6, 5, 1, 2, 4, 0>(p, m, &V3::y), sum<0, 6, 5, 4, 2, 3, 1>(p, m, &V3::z)};
        }
        return;
    }
    for (size_t k = 0; k < n; k++, m += n) {
        V3 value;
        for (size_t j = 0; j < n; j++) {
            const f32 z = p[j].z * m[j];
            value = {p[j].x * m[j] + value.x, p[j].y * m[j] + value.y, z + value.z};
        }
        out[k] = value;
    }
}

std::vector<V3> coefficientsOf(const std::vector<f32>& matrix, std::span<const V3> points) {
    std::vector<V3> out(points.size());
    coefficientsOf(matrix, points, out);
    return out;
}

template <SoftForm::Kind kind>
double term(const V3* c, int i, double u, double v, double w) {
    const auto at = [c, i](int k) -> double { return c[k][i]; };
    switch (kind) {
        case SoftForm::Straight: return u * at(1) + v * at(2) + w * at(3) + at(0);  // 0x1b3f20
        case SoftForm::Curved:                                                      // 0x1b3f80
            return (u * at(4) + v * at(5) + w * at(6) + at(1)) * u + v * at(2) + w * at(3) + at(0);
        case SoftForm::Cubic:  // 0x1b4030
            return ((u * at(7) + at(4)) * u + v * at(5) + w * at(6) + at(1)) * u + v * at(2) + w * at(3) + at(0);
        case SoftForm::Sheet:  // 0x1b41d0
            return (u * u * at(9) + u * at(8) + at(5)) * (v * v) + (u * u * at(7) + u * at(6) + at(2)) * v + u * u * at(4) + u * at(1) +
                   w * at(3) + at(0);
        case SoftForm::Tube:  // 0x1b42c0
            return (at(7) * v + at(8) * w + at(6)) * (u * u) + (at(4) * v + at(5) * w + at(3)) * u + at(1) * v + at(2) * w + at(0);
        case SoftForm::Beam: {  // 0x1b4cc0: stored after each power of u
            const f32 a = at(3) * (v * w) + at(1) * v + at(2) * w + at(0);
            const f32 b = (at(7) * (v * w) + at(5) * v + at(6) * w + at(4)) * u + a;
            return (at(11) * (v * w) + at(9) * v + at(10) * w + at(8)) * (u * u) + b;
        }
        case SoftForm::Block:  // 0x1b45c0, and 0x1b5020 for the round one
        case SoftForm::RoundBlock: break;
    }
    // Stored after each power of u, and so are the products with w
    const double vv = v * v, ww = w * w;
    const f32 vw = v * w, vvw = vv * w, w2 = ww, vww = v * ww, vvww = vv * ww;
    const f32 a = at(8) * vvww + at(5) * vww + at(7) * vvw + at(2) * w2 + at(4) * vw + at(1) * w + at(6) * vv + at(3) * v + at(0);
    const f32 uvw = u * v * w, uvww = u * v * ww, uvvw = vv * u * w, uww = ww * u, uvvww = vv * u * ww;
    const f32 b = at(17) * uvvww + at(14) * uvww + at(16) * uvvw + at(11) * uww + at(13) * uvw + at(10) * (u * w) + at(15) * (vv * u) + at(12) * (u * v) +
                  at(9) * u + a;
    const double uu = u * u;
    const f32 uuv = uu * v, uuvv = vv * uu, uuw = uu * w, uuvw = uuv * w, uuvvw = uuvv * w, uuww = ww * uu, uuvww = uuv * ww;
    return at(26) * (ww * uuvv) + at(23) * uuvww + at(25) * uuvvw + at(20) * uuww + at(22) * uuvw + at(19) * uuw + at(24) * uuvv + at(21) * uuv +
           at(18) * uu + b;
}

SoftLink linkOf(const Frame& frame) { return static_cast<SoftLink>(frame.body->flags2 & 3); }

SoftBody* bodyOf(const Frame& frame) { return frame.soft ? frame.soft->body.get() : nullptr; }

// Where it hangs in its parent (1a62c1: a root goes by its pack's place)
const V3& hangsAt(const Frame& frame) { return frame.body->fixedPlace ? frame.body->rest.position : frame.pack->place.position; }

// The next bent one that a frame hangs on, however far up, and the frame directly below that one: its link and its hanging
// place count for everything that hangs on it (1a6268, 1a5e60, 19b60a)
struct Bent {
    const Frame *up = nullptr, *below = nullptr;
    explicit operator bool() const { return up && linkOf(*below) != SoftLink::None; }
};

Bent bentAbove(const Frame& frame) {
    const Frame* below = &frame;
    while (below->parent && !bodyOf(*below->parent)) below = below->parent;
    return {below->parent, below};
}

// 0x1a6210 for a frame that is not bent itself
V3 stiffMiddle(const Frame& frame) {
    const Bent bent = bentAbove(frame);
    if (!bent) return frame.pose.position;
    const Frame* up = bent.up;
    const V3& at = hangsAt(*bent.below);
    const V3 off = frame.pose.position - point(up->pose, at);
    return off + bodyOf(*up)->at(at);
}

// 0x1a5dd0 for a frame that is not bent itself
AxesPlace stiffAxes(const Frame& frame) {
    AxesPlace out{frame.pose.position, axesOf(frame.pose.turn)};
    const Bent bent = bentAbove(frame);
    if (!bent) return out;
    const Frame* up = bent.up;
    const V3& at = hangsAt(*bent.below);
    out.position -= point(up->pose, at);
    SoftBody& bend = *bodyOf(*up);
    if (linkOf(*bent.below) == SoftLink::Place) {
        out.position += bend.at(at);
        return out;
    }
    out.position = rotateBack(up->pose.turn, out.position);
    out.axes = multiplyBack(axesOf(up->pose.turn), out.axes);
    // Three places about it make the axes there
    constexpr double kStep = 0.03125;
    const V3 low = bend.at({at.x - kStep, at.y, at.z - kStep}), high = bend.at({at.x - kStep, at.y, at.z + kStep}), front = bend.at({at.x + kStep, at.y, at.z});
    AxesPlace there;
    const V3 halfFront{front.x * 0.5, front.y * 0.5, front.z * 0.5};
    const f32 x = high.x + low.x, z = high.z + low.z;
    const double y = high.y + low.y;
    there.position.x = f32(x * 0.25) + halfFront.x;
    there.position.y = f32(y * 0.25) + halfFront.y;
    there.position.z = (high.z + low.z) * 0.25 + halfFront.z;
    there.axes[0] = {front.x - f32(x * 0.5), front.y - f32(y * 0.5), front.z - z * 0.5};
    there.axes[2] = high - low;
    straighten(there.axes, 0, 2);
    out.position = point(there, out.position);
    out.axes = multiply(there.axes, out.axes);
    return out;
}

Pose stiffPose(const Frame& frame) {
    const AxesPlace place = stiffAxes(frame);
    return {place.position, turnOf(place.axes)};
}

}  // namespace

size_t SoftForm::points() const { return standardPoints(kind).size(); }

V3 evaluate(SoftForm form, std::span<const V3> c, const V3& p) {
    const Order o = orderOf(form.axis);
    const double u = p[o.u], v = p[o.v], w = p[o.w];
    // Choose the form once. Keeping x, y and z side by side lets the compiler
    // share powers and vectorize without changing the stores within a term.
    const auto all = [&]<SoftForm::Kind kind>() -> V3 {
        return {term<kind>(c.data(), 0, u, v, w), term<kind>(c.data(), 1, u, v, w), term<kind>(c.data(), 2, u, v, w)};
    };
    switch (form.kind) {
        case SoftForm::Straight: return all.template operator()<SoftForm::Straight>();
        case SoftForm::Curved: return all.template operator()<SoftForm::Curved>();
        case SoftForm::Cubic: return all.template operator()<SoftForm::Cubic>();
        case SoftForm::Sheet: return all.template operator()<SoftForm::Sheet>();
        case SoftForm::Tube: return all.template operator()<SoftForm::Tube>();
        case SoftForm::Beam: return all.template operator()<SoftForm::Beam>();
        default: return all.template operator()<SoftForm::Block>();
    }
}

// ---- Shapes

namespace {
constexpr uint8_t kBoxOfPicture = 0x40;  // l1_frame +30

Box fileBox(const pita::Object& frame) {
    Box out;
    for (int i = 0; i < 3; i++) {
        out.centre[i] = frame.number(static_cast<uint16_t>(0x90 + 4 * i));
        out.half[i] = frame.number(static_cast<uint16_t>(0x9c + 4 * i));
    }
    return out;
}
}  // namespace

Box pictureBox(const pita::Pack& pack, const pita::Frame& frame) {
    const pita::Object& object = pack.objects.at(frame.object);
    const auto index = static_cast<size_t>(&frame - pack.frames.data());
    // 0x1c0950, 0x1c0970
    const auto within = [&](size_t of, V3& p) {
        for (; of != index; of = pack.frames[of].parent) {
            const pita::Frame& f = pack.frames[of];
            if (f.parent == pita::Frame::kNoParent) return false;
            p = point(Pose{f.rest.position, f.rest.rotation}, p);
        }
        return true;
    };
    V3 low{1e19f, 1e19f, 1e19f}, high{-1e19f, -1e19f, -1e19f};
    const auto grow = [&](const V3& a, const V3& b) {
        for (int i = 0; i < 3; i++) low[i] = std::min<double>(low[i], a[i]), high[i] = std::max<double>(high[i], b[i]);
    };
    if (pack.mesh)
        for (const pita::Vertex& v : pack.mesh->vertices)
            if (V3 p = v.position; within(v.frame, p)) grow(p, p);
    for (const uint32_t f : pack.functions) {
        const pita::Object& o = pack.objects[f];
        if (!o.info || o.info->name != "l1_rtf_sprite") continue;
        V3 p{o.number(0x0c), o.number(0x10), o.number(0x14)};
        if (!within(o.byte(0x28), p)) continue;
        const double size = o.number(0x48);
        const V3 a{p.x - size, p.y - size, p.z - size}, b{p.x + size, p.y + size, p.z + size};
        V3 middle, reach;  // 0x1e3770
        for (int i = 0; i < 3; i++) middle[i] = (a[i] + b[i]) * 0.5, reach[i] = (b[i] - a[i]) * 0.5;
        grow(middle - reach, middle + reach);
    }
    if (!(object.byte(0x30) & kBoxOfPicture)) {
        const Box own = fileBox(object);
        grow(own.centre - own.half, own.centre + own.half);
    }
    const bool any = !(low.x > high.x || low.y > high.y || low.z > high.z);
    Box out;
    for (int i = 0; i < 3; i++) {
        out.centre[i] = any ? (high[i] + low[i]) * 0.5 : 0.0;
        out.half[i] = std::max(any ? static_cast<double>(f32((high[i] - low[i]) * 0.5)) : 0.0, 0.0009765625);
    }
    return out;
}

SoftShape SoftShape::of(const pita::Pack& pack, const pita::Frame& frame, const FrameData* body) {
    const pita::Object& object = pack.objects.at(frame.object);
    const Box box = body && body->bends ? Box{(*body->bends)[0], (*body->bends)[1]} : object.byte(0x30) & kBoxOfPicture ? pictureBox(pack, frame) : fileBox(object);
    SoftShape out;
    out.centre = box.centre;
    for (int i = 0; i < 3; i++) out.half[i] = std::max<double>(box.half[i], 0.0625);
    out.setForm({object.byte(0x2e), object.byte(0x2f)});
    return out;
}

void SoftShape::setForm(SoftForm form) {
    if (!form.points() || form.axis > 2) throw std::runtime_error("a soft body of the unknown kind " + std::to_string(form.kind));
    rest = {form, pointsIn(form, centre, half)};
    inverse = matrixOf(form, rest.at);
}

std::vector<V3> SoftShape::coefficients(std::span<const V3> points) const { return coefficientsOf(inverse, points); }

SoftPoints SoftShape::scaled(const V3& by) const {
    SoftPoints out = rest;
    for (V3& p : out.at) p = {by.x * p.x, p.y * by.y, p.z * by.z};
    return out;
}

SoftPoints SoftShape::scaled(const V3& by, const V3& about) const {
    SoftPoints out = rest;
    for (V3& p : out.at)
        for (int i = 0; i < 3; i++) p[i] = (p[i] - about[i]) * by[i] + about[i];
    return out;
}

SoftPoints SoftShape::growth(const V3& by, const V3& about) const {
    SoftPoints out = rest;
    for (V3& p : out.at)
        for (int i = 0; i < 3; i++) p[i] = ((p[i] - about[i]) * by[i] + about[i]) - p[i];
    return out;
}

SoftPoints SoftShape::growth(const V3& by) const { return scaled({by.x - 1.0, by.y - 1.0, by.z - 1.0}); }

SoftPoints SoftShape::convert(const SoftPoints& from, SoftForm to, bool differences) const {
    if (from.form == to) return from;
    const std::vector<V3> source = pointsIn(from.form, centre, half), target = pointsIn(to, centre, half);
    std::vector<V3> points = from.at;
    if (differences)
        for (size_t i = 0; i < points.size(); i++) points[i] += source[i];
    const std::vector<V3> c = coefficientsOf(matrixOf(from.form, source), points);
    SoftPoints out{to, {}};
    for (const V3& p : target) {
        out.at.push_back(evaluate(from.form, c, p));
        if (differences) out.at.back() -= p;
    }
    return out;
}

// ---- Bodies

// 0x19ab90
SoftBody::SoftBody(SoftBodies& all, Frame& of, std::shared_ptr<const SoftShape> form)
    : frame(of), shape(std::move(form)), link(linkOf(of)), all_(all), points_(shape->rest.at), speeds_(points_.size()), coefficients_(points_.size()) {
    all_.lists_[0].push_back(this);
    setSpring();
}

SoftBody::~SoftBody() { std::erase(all_.lists_[moving_], this); }

void SoftBody::setMoving(bool on) {
    if (on && keeps) return;
    std::erase(all_.lists_[moving_], this);
    all_.lists_[on].push_back(this);
    moving_ = on;
    priority = 0;
    if (on) std::fill(speeds_.begin(), speeds_.end(), V3{});
}

SoftPoints SoftBody::points(SoftForm in) const { return shape->convert({form(), points_}, in, false); }
SoftPoints SoftBody::speeds(SoftForm in) const { return shape->convert({form(), speeds_}, in, true); }
SoftPoints SoftBody::rest(SoftForm in) const { return shape->convert(shape->rest, in, false); }

void SoftBody::setPoints(const SoftPoints& to) {
    if (!moving_) setMoving(true);
    points_ = shape->convert(to, form(), false).at;
    touch();
}

void SoftBody::setSpeeds(const SoftPoints& to) {
    if (!moving_) setMoving(true);
    speeds_ = shape->convert(to, form(), true).at;
}

void SoftBody::push(const SoftPoints& by, double times) {
    if (!moving_) setMoving(true);
    const SoftPoints own = shape->convert(by, form(), true);
    const f32 t = times;
    for (size_t i = 0; i < speeds_.size(); i++) speeds_[i] = {t * own.at[i].x + speeds_[i].x, t * own.at[i].y + speeds_[i].y, t * own.at[i].z + speeds_[i].z};
    touch();
}

void SoftBody::pullTo(const SoftPoints& to, double frequency, double damping) {
    const SoftPoints own = shape->convert(to, form(), false);
    const SpringGains g = springGains(frequency, damping, all_.time);
    SoftPoints change{form(), std::vector<V3>(points_.size())};
    for (size_t i = 0; i < points_.size(); i++) {
        const V3 &t = own.at[i], &p = points_[i], &v = speeds_[i];
        const f32 left = t.z - p.z;
        const V3 pull{g.way * (t.x - p.x), g.way * (t.y - p.y), g.way * left};
        const f32 holdY = g.speed * v.y, holdZ = g.speed * v.z;
        change.at[i] = {pull.x - g.speed * v.x, pull.y - holdY, pull.z - holdZ};
    }
    push(change, all_.time.seconds);
}

void SoftBody::setSpring(double frequency, double damping) { spring = springGains(frequency, damping, all_.time); }

// The later versions' is six times as fast (PS2 0x19da90 with 0x350798 and 0x350790, HD 0x2665a4). A push of 16 or 32 a second into the Xbox's
// would carry a thing out of all shape
void SoftBody::setSpring() { all_.time.laterRules ? setSpring(6.0, 0.375) : setSpring(1.0, 0.5); }

void SoftBody::setForce(const SpringGains& force) { spring = springOf(force, all_.time); }

void SoftBody::grow(const V3& by) { push(shape->growth(by), f32(spring.way / (all_.time.rate - spring.speed))); }

std::optional<SoftPoints> SoftBody::bent(const std::array<V3, 3>& by, bool differences) const {
    if (form().kind != SoftForm::Curved) return std::nullopt;
    const std::vector<V3>& rest = shape->rest.at;
    SoftPoints out = shape->rest;
    const V3 middle = by[1] + rest[3];
    const bool later = all_.time.laterRules;  // PS2 0x19f630, HD 0x2697b8
    out.at[3] = differences ? by[1] : middle;
    for (size_t end = 0; end < 2; end++) {
        const V3 *at = &rest[end * 4], &moved = by[end * 2];
        const V3 &a = at[0], &b = at[1], &c = at[2];
        // The middle of its three points, and the way from between the first two to the third
        const V3 between{(a.x + b.x) * 0.5, (a.y + b.y) * 0.5, 0};
        const f32 z = b.z + a.z;
        const V3 up{c.x - between.x, c.y - between.y, c.z - z * 0.5};
        const V3 centre{f32((a.x + b.x) * 0.25) + c.x * 0.5, (b.y + a.y) * 0.25 + c.y * 0.5, f32(z * 0.25) + f32(c.z * 0.5)};
        V3 way{(centre.x + moved.x) - middle.x, (centre.y + moved.y) - middle.y, f32(centre.z + moved.z) - middle.z};
        if (end == 0) way = -way;
        const Q4 turn = later ? bringX(way) : form().axis == 0 ? bringXY(way, up) : form().axis == 1 ? bringYZ(way, up) : bringZX(way, up);
        const V3 to{centre.x + moved.x, centre.y + moved.y, centre.z + moved.z};
        for (size_t i = 0; i < 3; i++) {
            V3& p = out.at[end * 4 + i];
            p = rotate(turn, at[i] - centre) + to;
            if (differences) p -= at[i];
        }
    }
    if (!later) return out;
    const auto stays = [&](size_t point, int axis) { out.at[point][axis] = differences ? f32(0) : rest[point][axis]; };
    if (frame.pack->kind == 6) {
        // A car's ends keep their height unless they are to go up or down
        if (by[0].z == 0) stays(0, 2), stays(1, 2);
        if (by[2].z == 0) stays(4, 2), stays(5, 2);
    } else if (std::max(std::abs(shape->half.y.value()), std::abs(shape->half.z.value())) >= 8 && squared(by[0]) == 0) {
        // The foot of a wide thing stays flat on the ground
        for (size_t i = 0; i < 3; i++) stays(i, 0);
    }
    return out;
}

bool SoftBody::bendTo(const std::array<V3, 3>& by, double frequency, double damping) {
    const std::optional<SoftPoints> to = bent(by, false);
    if (to) pullTo(*to, frequency, damping);
    return to.has_value();
}

SoftPoints SoftBody::toPut(const V3& p, const V3& there) {
    const size_t n = points_.size();
    const V3& half = shape->half;
    const f32 near = std::sqrt(half.x * half.x + half.y * half.y + half.z * half.z) * 0.0625;
    std::vector<f32> powers(n), parts(n);  // 0x19b3b0: how much of the place each point has
    weights(form(), p, powers.data());
    for (size_t i = 0; i < n; i++) {
        double sum = 0;
        for (size_t k = 0; k < n; k++) sum += shape->inverse[k * n + i] * powers[k];
        parts[i] = sum;
    }
    const SoftPoints now = points();
    SoftPoints out = shape->rest;
    setPoints(out);
    const V3 at = this->at(p);
    const V3 way = rotateBack(frame.pose.turn, {there.x - at.x, there.y - at.y, there.z - at.z});
    double all = 0;
    for (size_t i = 0; i < n; i++) {
        const double part = parts[i];
        if (!(part > 0)) {
            parts[i] = 0;
            continue;
        }
        const double x = out.at[i].x - p.x, y = out.at[i].y - p.y, z = out.at[i].z - p.z;
        parts[i] = 1.0 / (y * y + z * z + x * x + near);
        all += part * parts[i];
    }
    const f32 scale = 1.0 / all;
    for (size_t i = 0; i < n; i++) {
        const double part = scale * parts[i];
        const f32 y = way.y * part, z = way.z * part;
        out.at[i] = {way.x * part + out.at[i].x, y + out.at[i].y, z + out.at[i].z};
    }
    setPoints(now);
    return out;
}

void SoftBody::touch() {
    known_ = false;
    for (Frame* child : frame.children)
        if (SoftBody* body = bodyOf(*child); body && linkOf(*child) != SoftLink::None) body->touch();
}

const std::vector<V3>& SoftBody::coefficients() {
    if (!known_) {
        known_ = true;
        find();
    }
    return coefficients_;
}

void SoftBody::find() {
    SoftBody* above = frame.parent ? bodyOf(*frame.parent) : nullptr;
    AxesPlace place{frame.pose.position, axesOf(frame.pose.turn)};
    if (frame.parent && (link == SoftLink::Place || (!above && link == SoftLink::Bends))) place.position = stiffMiddle(frame);
    else if (frame.parent && link == SoftLink::Pose) place = stiffAxes(frame);
    if (points_.size() != coefficients_.size() || points_.size() > kBlock.size()) throw std::logic_error("wrong number of control points");
    std::array<V3, kBlock.size()> storage;
    const std::span<V3> there(storage.data(), points_.size());
    for (size_t i = 0; i < points_.size(); i++) there[i] = point(place, points_[i]);
    if (above && link == SoftLink::Bends)
        for (V3& p : there) p = above->at(pointBack(frame.parent->pose, p));
    coefficientsOf(shape->inverse, there, coefficients_);
    for (Below& below : below_) below.link = SoftLink::None;
}

V3 SoftBody::at(const V3& p) { return evaluate(form(), coefficients(), p); }

AxesPlace SoftBody::axesAt(const V3& p) {
    constexpr double kStep = 0.015625;
    AxesPlace out{at(p), {}};
    for (int i = 0; i < 3; i++) {
        V3 low = p, high = p;
        low[i] = p[i] - kStep, high[i] = p[i] + kStep;
        const V3 a = at(low), b = at(high);
        out.axes[i] = {(b.x - a.x) * 32.0, (b.y - a.y) * 32.0, (b.z - a.z) * 32.0};
    }
    return out;
}

void SoftBody::step() {
    const double dt = all_.time.seconds;
    for (size_t i = 0; i < points_.size(); i++)
        for (int k = 0; k < 3; k++) {
            f32 &p = points_[i][k], &v = speeds_[i][k];
            const double faster = ((shape->rest.at[i][k] - p) * spring.way - v * spring.speed) * dt + v;
            v = faster;
            p = dt * faster + p;
        }
}

bool SoftBody::atRest() const {
    const double least = all_.time.laterRules ? 0x1p-16 : 0x1p-10;  // PS2 0x19edf0, HD 0x268538
    for (size_t i = 0; i < points_.size(); i++) {
        const V3 &r = shape->rest.at[i], &p = points_[i], &v = speeds_[i];
        const double x = r.x - p.x, y = r.y - p.y, z = r.z - p.z;
        if (z * z + y * y + x * x + v.x * v.x + v.y * v.y + v.z * v.z >= least) return false;
    }
    return true;
}

// ---- All of them

SoftBody* SoftBodies::of(const Frame& frame) { return bodyOf(frame); }

std::shared_ptr<const SoftShape> SoftBodies::shape(Frame& frame) {
    if (!frame.soft) frame.soft = std::make_shared<Soft>();
    if (!frame.soft->shape) {
        std::shared_ptr<const SoftShape>& shared = shapes_[frame.data];
        if (!shared) shared = std::make_shared<SoftShape>(SoftShape::of(*frame.pack->data, *frame.data, frame.body));
        frame.soft->shape = shared;
    }
    return frame.soft->shape;
}

std::shared_ptr<const SoftShape> SoftBodies::seen(const Frame& frame) const {
    if (frame.soft && frame.soft->shape) return frame.soft->shape;
    if (const auto shared = shapes_.find(frame.data); shared != shapes_.end()) return shared->second;
    return std::make_shared<SoftShape>(SoftShape::of(*frame.pack->data, *frame.data, frame.body));
}

SoftBody* SoftBodies::bend(Frame& frame) {
    if (SoftBody* body = bodyOf(frame)) return body;
    return frame.body->flags & kMayBend ? &force(frame) : nullptr;
}

// Where a stiff frame was drawn a step ago
Pose SoftBodies::drawnBefore(const Frame& frame) {
    if (const Bent bent = bentAbove(frame))
        for (const auto& below : bodyOf(*bent.up)->below_)
            if (below.frame == &frame) return below.before;
    return frame.before;
}

SoftBody& SoftBodies::force(Frame& frame) {
    if (SoftBody* body = bodyOf(frame)) return *body;
    std::shared_ptr<const SoftShape> own = shape(frame);
    frame.soft->body = std::make_unique<SoftBody>(*this, frame, std::move(own));
    // Until now it was drawn as it is at rest
    SoftBody& body = *frame.soft->body;
    const Pose was = drawnBefore(frame);
    std::vector<V3> there;
    for (const V3& p : body.shape->rest.at) there.push_back(point(was, p));
    body.before = body.shape->coefficients(there);
    body.stood = body.shape->rest.at;
    for (Frame* child : frame.children)  // 0x19a860
        if (linkOf(*child) == SoftLink::Bends) force(*child);
    return *frame.soft->body;
}

void SoftBodies::release(Frame& frame) {
    const SoftBody* body = bodyOf(frame);
    if (!body) return;
    // A step ago what goes with it was drawn on the bent one still
    const auto keep = [&](const Frame& above, const auto& self) -> void {
        for (Frame* child : above.children) {
            for (const auto& below : body->below_)
                if (below.frame == child) child->before = below.before;
            if (!bodyOf(*child)) self(*child, self);
        }
    };
    keep(frame, keep);
    frame.soft->body.reset();
}

SoftBody& SoftBodies::change(Frame& frame, SoftForm form) {
    SoftBody& body = force(frame);
    if (body.form() == form) return body;
    const SoftPoints points = body.points();
    release(frame);
    frame.pack->solidsMade = false;  // 0x1c1660
    auto own = std::make_shared<SoftShape>(*frame.soft->shape);
    own->setForm(form);
    frame.soft->shape = std::move(own);
    SoftBody& out = force(frame);
    out.setPoints(points);
    return out;
}

void SoftBodies::bendAsOne(Frame& frame) {
    SoftBody* body = bend(frame);
    if (!body) return;
    body->link = SoftLink::Bends;
    for (Frame* child : frame.children) bendAsOne(*child);
}

void SoftBodies::bendAsData(Frame& frame) {
    SoftBody* body = bodyOf(frame);
    if (!body) return;
    body->link = linkOf(frame);
    for (Frame* child : frame.children) bendAsData(*child);
}

bool SoftBodies::ownShape(const Frame& frame) const {
    if (!frame.soft || !frame.soft->shape) return false;
    const auto shared = shapes_.find(frame.data);
    return shared == shapes_.end() || shared->second != frame.soft->shape;
}

void SoftBodies::restore(Frame& frame) {
    const SoftBody* body = bodyOf(frame);
    if (!body) {
        if (frame.soft) frame.soft->shape = nullptr;
        return;
    }
    const SoftPoints points = body->points();
    release(frame);
    frame.soft->shape = nullptr;
    force(frame).setPoints(points);
}

void SoftBodies::hung(Frame& frame) {
    if (frame.parent && bodyOf(*frame.parent) && linkOf(frame) == SoftLink::Bends) force(frame);
}

bool SoftBody::Below::matches(const Frame& child, const Frame& up, const Frame& hanger) const {
    return frame == &child && link == linkOf(hanger) && !std::memcmp(&own, &child.pose, sizeof own) &&
           !std::memcmp(&parent, &up.pose, sizeof parent) && !std::memcmp(&at, &hangsAt(hanger), sizeof at);
}

Pose SoftBody::Below::pose(const Frame& child, const Frame& up, const Frame& hanger) {
    if (matches(child, up, hanger)) return drawn;
    frame = &child;
    own = child.pose;
    parent = up.pose;
    at = hangsAt(hanger);
    link = linkOf(hanger);
    drawn = stiffPose(child);
    return drawn;
}

void SoftBodies::beginStep() { places(true); }

void SoftBodies::places(bool begin) {
    const auto placeBelow = [begin](const Frame& frame, SoftBody& body, const Frame* hanger, size_t& count, const auto& self) -> void {
        for (const Frame* child : frame.children) {
            // Without a link to the bent one, nothing below follows it either
            if (bodyOf(*child) || (!hanger && linkOf(*child) == SoftLink::None)) continue;
            const Frame* first = hanger ? hanger : child;
            if (body.below_.size() == count) {
                if (!begin) return;
                body.below_.emplace_back();
            }
            auto& below = body.below_[count++];
            if (begin) below.before = below.pose(*child, body.frame, *first);
            else if (below.frame == child) below.pose(*child, body.frame, *first);
            self(*child, body, first, count, self);
        }
    };
    for (const auto& list : lists_)
        for (SoftBody* body : list) {
            if (begin) {
                // A fixed pack never enters the rigid body's step list. Its initial
                // jump ends here too, once there is a previous bend to draw from.
                if (body->frame.jumped) {
                    body->frame.before = body->frame.pose;
                    body->frame.jumped = false;
                }
                body->before = body->coefficients();
                body->stood = body->points_;
            }
            size_t count = 0;
            placeBelow(body->frame, *body, nullptr, count, placeBelow);
            if (begin) body->below_.resize(count);
        }
}

// What a level has bent while it was read has its spring already
void SoftBodies::setLaterRules(bool on) {
    if (time.laterRules == on) return;
    time.laterRules = on;
    for (const auto& list : lists_)
        for (SoftBody* body : list) body->setSpring();
}

void SoftBodies::step(uint32_t ticks) {
    // 0x19ad40: what hangs on it and is not in the moving list itself
    const auto touchBelow = [](const Frame& frame, const auto& self) -> void {
        for (const Frame* child : frame.children)
            if (SoftBody* body = bodyOf(*child); body && !body->moving_) body->known_ = false, self(*child, self);
    };
    const std::vector<SoftBody*> moving = lists_[1];
    for (auto it = moving.rbegin(); it != moving.rend(); ++it) {
        SoftBody& body = **it;
        body.known_ = false;
        if (body.frame.active) touchBelow(body.frame, touchBelow);
        body.priority = 0;
        body.step();
    }
    if (ticks & 0x7f) return;
    // About once a second those that have come to rest go: first the moving ones, so that what bends with one of them can go too
    for (const bool moves : {true, false}) {
        const std::vector<SoftBody*> all = lists_[moves];
        for (auto it = all.rbegin(); it != all.rend(); ++it) {
            const SoftBody& body = **it;
            const bool bendsWithParent = body.frame.parent && bodyOf(*body.frame.parent) && body.link == SoftLink::Bends;
            if (!body.keeps && !bendsWithParent && body.atRest()) release(body.frame);
        }
    }
}

void SoftBodies::endStep(bool forPicture) {
    for (const auto& list : lists_)
        for (SoftBody* body : list) body->coefficients();
    if (forPicture) places(false);
}

// ---- Frames

void softMoved(Frame& frame) {
    if (SoftBody* body = bodyOf(frame)) body->moved();
}

std::optional<StiffPlace> placeOnBent(const Frame& frame) {
    if (bodyOf(frame)) return std::nullopt;
    const Bent bent = bentAbove(frame);
    if (!bent) return std::nullopt;
    SoftBody& body = *bodyOf(*bent.up);
    body.coefficients();
    for (const auto& below : body.below_)
        if (below.frame == &frame) return StiffPlace{below.matches(frame, *bent.up, *bent.below) ? below.drawn : stiffPose(frame), below.before};
    return StiffPlace{stiffPose(frame), frame.before};
}

V3 softMiddle(const Frame& frame) {
    SoftBody* body = bodyOf(frame);
    return body ? body->at({}) : stiffMiddle(frame);
}

AxesPlace softAxes(const Frame& frame) {
    SoftBody* body = bodyOf(frame);
    if (!body) return stiffAxes(frame);
    return {body->at({}), axesOf(frame.pose.turn)};
}

V3 softPointBefore(const Frame& frame, const V3& p) {
    if (frame.jumped) return softPoint(frame, p);
    if (const SoftBody* body = bodyOf(frame); body && !body->before.empty()) return evaluate(body->form(), body->before, p);
    return point(SoftBodies::drawnBefore(frame), p);
}
V3 softPoint(const Frame& frame, const V3& p) {
    if (SoftBody* body = bodyOf(frame)) return body->at(p);
    return rotate(frame.pose.turn, p) + stiffMiddle(frame);
}

V3 middleOf(const Shape& shape) {
    std::vector<V3> points = shape.points;
    if (shape.kind == ShapeKind::Line) points = {shape.points[0] - shape.points[1], shape.points[0] + shape.points[1]};
    V3 low = points.front(), high = low;
    for (const V3& p : points)
        for (int i = 0; i < 3; i++) {
            if (p[i] < low[i]) low[i] = p[i];
            if (p[i] > high[i]) high[i] = p[i];
        }
    return {(high.x + low.x) * 0.5, (high.y + low.y) * 0.5, (high.z + low.z) * 0.5};
}

V3 middleOf(const Frame& frame, const Shape& shape) {
    const V3 middle = middleOf(shape);
    return shape.flags & Shape::kBends ? softPoint(frame, middle) : point(frame.pose, middle);
}

namespace {

// Three equations: `by` in parts of the axes. 0x1ecf70, 0x1ed2c0, which work for any number of them; false: the axes lie in one plane
bool inPartsOf(Axes a, V3& by) {
    std::array<int, 3> row{0, 1, 2};
    double volume = 1;
    for (int c = 0; c < 2; c++) {
        auto& first = row[static_cast<size_t>(c)];
        for (int i = c + 1; i < 3; i++)
            if (auto& other = row[static_cast<size_t>(i)]; std::abs(a[c][first]) < std::abs(a[c][other])) std::swap(first, other), volume = -volume;
        if (a[c][first] == 0) return false;
        volume *= a[c][first];
        for (int i = c + 1; i < 3; i++) {
            const int r = row[static_cast<size_t>(i)];
            a[c][r] = a[c][r] / a[c][first];
            for (int k = c + 1; k < 3; k++) a[k][r] = a[k][r] - a[c][r] * a[k][first];
        }
    }
    const auto [r0, r1, r2] = row;
    if (a[2][r2] * volume == 0) return false;
    const f32 x = by[r0], y = by[r1] - a[0][r1] * x, z = by[r2] - (a[1][r2] * y + a[0][r2] * x);
    by.z = z / a[2][r2];
    by.y = (y - by.z * a[2][r1]) / a[1][r1];
    by.x = (x - (by.z * a[2][r0] + by.y * a[1][r0])) / a[0][r0];
    return true;
}

}  // namespace

V3 softPointBack(const Frame& frame, const V3& p) {
    SoftBody* body = SoftBodies::of(frame);
    if (!body) return pointBack(frame.pose, p);
    const auto off = [&](const V3& at) {
        const V3 there = body->at(at);
        const double x = there.x - p.x, y = there.y - p.y, z = there.z - p.z;
        return z * z + y * y + x * x;
    };
    // From its middle or from where it would be if it were stiff, whichever is nearer; then by steps to where it would be if it went on straight
    const f32 fromMiddle = off({});
    V3 at = pointBack(frame.pose, p);
    if (fromMiddle <= off(at)) at = {};
    for (int i = 0; i < 32; i++) {
        const AxesPlace there = body->axesAt(at);
        const double last = p.z - there.position.z;
        V3 step{p.x - there.position.x, p.y - there.position.y, last};
        const f32 left = step.x * step.x + step.y * step.y + last * last;
        if (left <= 0.03125 * 0.03125 || !inPartsOf(there.axes, step)) return at;
        const V3 from = at;
        at = step + from;
        f32 part = 1.0;
        for (int k = 0; k < 16 && off(at) > left; k++) {  // too far: half of it
            part = part * 0.5;
            const f32 y = step.y * part, z = step.z * part;
            at = {step.x * part + from.x, y + from.y, z + from.z};
        }
    }
    return at;
}

Pose softPose(const Frame& frame, const Pose& p) {
    SoftBody* body = bodyOf(frame);
    if (!body) return multiply(Pose{stiffMiddle(frame), frame.pose.turn}, p);
    const AxesPlace there = body->axesAt(p.position);
    const Axes axes = multiply(there.axes, axesOf(p.turn));
    return {there.position, bringXY(axes[0], axes[2])};
}

AxesPlace softAxes(const Frame& frame, const AxesPlace& p) {
    if (SoftBody* body = bodyOf(frame)) return body->axesAt(p.position);
    // 0x1e1ef0
    const AxesPlace own{stiffMiddle(frame), axesOf(frame.pose.turn)};
    AxesPlace out;
    out.position = point(own, p.position);
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) out.axes[i][k] = own.axes[2][k] * p.axes[i].z + own.axes[0][k] * p.axes[i].x + own.axes[1][k] * p.axes[i].y;
    return out;
}

void softRay(const Frame& frame, const V3& p, const V3& way, V3& outPoint, V3& outWay) {
    if (SoftBody* body = bodyOf(frame)) {
        const AxesPlace there = body->axesAt(p);
        outPoint = there.position;
        outWay = fromAxes(there.axes, way);
        normalize(outWay);
        return;
    }
    outPoint = rotate(frame.pose.turn, p) + stiffMiddle(frame);
    outWay = rotate(frame.pose.turn, way);
}

V3 softBall(const Frame& frame, const V3& centre, f32& radius) {
    SoftBody* body = bodyOf(frame);
    if (!body) return softPoint(frame, centre);
    const AxesPlace there = body->axesAt(centre);
    const V3 &a = there.axes[0], &b = there.axes[1], &c = there.axes[2];
    const f32 size = std::sqrt((a.x * a.x + c.x * c.x + b.x * b.x + a.y * a.y + a.z * a.z + b.y * b.y + b.z * b.z + c.y * c.y + c.z * c.z) * (1.0f / 3.0f));
    radius = size * radius;
    return there.position;
}

SoftMotion softMotion(const Frame& frame) {
    const V3 &v = frame.speed.linear, &w = frame.speed.angular;
    if (SoftBody* body = bodyOf(frame)) {
        SoftMotion out{body->form(), body->coefficients(), {}};
        const SoftPoints points = body->points(), speeds = body->speeds(body->form());
        std::vector<V3> there;
        for (size_t i = 0; i < points.at.size(); i++)
            there.push_back(rotate(frame.pose.turn, speeds.at[i]) + v + cross(w, rotate(frame.pose.turn, points.at[i])));
        out.speeds = body->shape->coefficients(there);
        return out;
    }
    V3 place = frame.pose.position, speed = v;
    if (const Bent bent = bentAbove(frame)) {
        const Frame* up = bent.up;
        const V3& at = hangsAt(*bent.below);
        const V3 arm = rotate(up->pose.turn, at), there = bodyOf(*up)->at(at);
        const double y = there.y - arm.y - up->pose.position.y;
        const V3 off{there.x - arm.x - up->pose.position.x, y, there.z - arm.z - up->pose.position.z};
        place = {off.x + place.x, place.y + y, place.z + off.z};
        speed -= cross(up->speed.angular, arm) + up->speed.linear;  // 0x1a54f0
        speed += softSpeed(*up, at);
        speed += cross(w, off);
    }
    const Axes axes = axesOf(frame.pose.turn);
    return {{0, SoftForm::Straight}, {place, axes[0], axes[1], axes[2]}, {speed, cross(w, axes[0]), cross(w, axes[1]), cross(w, axes[2])}};
}

V3 softSpeed(const Frame& frame, const V3& p) {
    const SoftMotion m = softMotion(frame);
    return evaluate(m.form, m.speeds, p);
}

}  // namespace rerun::physics
