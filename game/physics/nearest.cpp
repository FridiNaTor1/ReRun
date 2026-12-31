#include "physics/nearest.h"

#include <algorithm>

#include "physics/body.h"

namespace rerun::physics {
namespace {

struct D3 {
    double x, y, z;
};

// Up to four corners of the difference of the two hulls. A set of them is a number of four bits.
struct Simplex {
    std::array<size_t, 4> a, b;  // which points: 0x2c9d10, 0x2c9d00
    std::array<V3, 4> corner;    // 0x2c9d20
    double dots[4][4];           // 0x2c9a80
    double part[16][4];          // 0x2c9b00: how much of a set's nearest point is each corner's, times a number common to the set

    void measure(unsigned had, unsigned all, size_t n);  // 0x1d81b0
    bool nearestIn(unsigned set, unsigned all) const;    // 0x1d8070
    D3 point(unsigned set) const;                        // 0x1d8a80
    bool take(size_t n, unsigned& set, D3& way);         // 0x1d8bc0
};

void Simplex::measure(unsigned had, unsigned all, size_t n) {
    const unsigned one = 1u << n;
    const V3& c = corner[n];
    for (size_t i = 0; i < 4; i++)
        if (had >> i & 1) dots[n][i] = dots[i][n] = corner[i].z * c.z + corner[i].y * c.y + corner[i].x * c.x;
    dots[n][n] = c.y * c.y + c.x * c.x + c.z * c.z;
    part[one][n] = 1;
    for (size_t i = 0; i < 4; i++) {
        if (!(had >> i & 1)) continue;
        const unsigned two = 1u << i | one;
        part[two][i] = dots[n][n] - dots[n][i];
        part[two][n] = dots[i][i] - dots[i][n];
        for (size_t j = 0; j < i; j++) {
            if (!(had >> j & 1)) continue;
            const unsigned three = 1u << j | two, jn = 1u << j | one, ji = 1u << j | 1u << i;
            part[three][j] = (dots[n][i] - dots[n][j]) * part[two][n] + (dots[i][i] - dots[i][j]) * part[two][i];
            part[three][i] = (dots[n][j] - dots[n][i]) * part[jn][n] + (dots[j][j] - dots[j][i]) * part[jn][j];
            part[three][n] = (dots[i][j] - dots[i][n]) * part[ji][i] + (dots[j][j] - dots[j][n]) * part[ji][j];
        }
    }
    if (all != 15) return;
    const auto& d = dots;
    const auto& p = part;
    part[15][0] = (d[3][1] - d[3][0]) * p[14][3] + (d[2][1] - d[2][0]) * p[14][2] + (d[1][1] - d[1][0]) * p[14][1];
    part[15][1] = (d[0][0] - d[0][1]) * p[13][0] + (d[3][0] - d[3][1]) * p[13][3] + (d[2][0] - d[2][1]) * p[13][2];
    part[15][2] = (d[3][0] - d[3][2]) * p[11][3] + (d[0][0] - d[0][2]) * p[11][0] + (d[1][0] - d[1][2]) * p[11][1];
    part[15][3] = (d[2][0] - d[2][3]) * p[7][2] + (d[0][0] - d[0][3]) * p[7][0] + (d[1][0] - d[1][3]) * p[7][1];
}

bool Simplex::nearestIn(unsigned set, unsigned all) const {
    for (size_t i = 0; i < 4; i++) {
        const unsigned one = 1u << i;
        if (!(all & one)) continue;
        if (set & one ? part[set][i] <= 0 : part[set | one][i] > 0) return false;
    }
    return true;
}

D3 Simplex::point(unsigned set) const {
    D3 out{};
    double sum = 0;
    for (size_t i = 0; i < 4; i++) {
        if (!(set >> i & 1)) continue;
        const double share = part[set][i];
        sum = share + sum;
        out.x = corner[i].x * share + out.x;
        out.y = corner[i].y * share + out.y;
        out.z = corner[i].z * share + out.z;
    }
    sum = 1.0 / sum;
    return {sum * out.x, sum * out.y, sum * out.z};
}

bool Simplex::take(size_t n, unsigned& set, D3& way) {
    const unsigned had = set, one = 1u << n, all = had | one;
    measure(had, all, n);
    for (unsigned some = had; some; some--)
        if ((some & had) == some && nearestIn(some | one, all)) {
            set = some | one;
            way = point(set);
            return true;
        }
    set = one;
    way = {corner[n].x, corner[n].y, corner[n].z};
    return nearestIn(one, all);
}

void finish(const Simplex& simplex, unsigned set, const Solid& a, const Solid& b, Nearest& out) {  // 0x1d8c60
    out.a = out.b = {};
    double sum = 0;
    size_t cornersA = 0, cornersB = 0;
    for (size_t i = 0; i < 4; i++) {
        if (!(set >> i & 1)) continue;
        bool newA = true, newB = true;
        for (size_t k = 0; k < i; k++) {
            if (!(set >> k & 1)) continue;
            if (simplex.a[k] == simplex.a[i]) newA = false;
            if (simplex.b[k] == simplex.b[i]) newB = false;
        }
        cornersA += newA;
        cornersB += newB;
        const double share = simplex.part[set][i];
        sum = share + sum;
        for (int k = 0; k < 3; k++) {
            out.a[k] = a.points[simplex.a[i]][k] * share + out.a[k];
            out.b[k] = b.points[simplex.b[i]][k] * share + out.b[k];
        }
    }
    out.onFirstFace = cornersA >= 3;
    out.onFace = cornersB >= 3;
    const double scale = 1.0 / sum;
    out.a = out.a * scale;
    out.b = out.b * scale;
    out.round = {};
    for (const Solid* solid : {&a, &b}) {
        const std::vector<V3>& normals = solid->shape->normals;
        if (!solid->frame || solid->shape->kind != ShapeKind::Hull || normals.empty()) continue;
        double x = 0;
        f32 y, z;
        for (size_t i = 0; i < 4; i++) {
            if (!(set >> i & 1)) continue;
            // The points of a moving solid stand in pairs, now and later; the original takes them for all now and then all later,
            // and so reads another corner's normal
            size_t which = (solid == &a ? simplex.a : simplex.b)[i];
            if (which >= normals.size()) which -= normals.size();
            const double share = simplex.part[set][i];
            const V3& n = normals[which];
            x = n.x * share + x;
            y = n.y * share + y;
            z = n.z * share + z;
        }
        const V3 there = rotate(solid->frame->pose.turn, {x * scale, y * scale, z * scale});
        out.round = solid == &a ? out.round - there : there + out.round;
    }
}

}  // namespace

size_t support(const std::vector<V3>& points, double x, double y, double z) {
    size_t best = 0;
    double most = points[0].z * z + points[0].y * y + points[0].x * x;
    for (size_t i = 1; i < points.size(); i++) {
        const double along = points[i].z * z + points[i].y * y + points[i].x * x;
        if (along > most) most = along, best = i;
    }
    return best;
}

Nearness nearest(const Solid& a, const Solid& b, V3& axis, Nearest& out, bool later) {
    Simplex simplex;
    const double margins = a.margin + b.margin;
    const f32 margin = margins;
    const double reach = margins * margins;
    D3 way{axis.x, axis.y, axis.z};
    const auto length = [](const D3& v) { return v.z * v.z + v.y * v.y + v.x * v.x; };
    double size = length(way);
    unsigned set = 0;
    int nearly = 0, rounds = 0;
    double bestSquared = 0, bestSize = 1;
    f32 threshold = 0.984375;
    for (;;) {
        size_t n = 0;
        while (set >> n & 1) n++;
        simplex.a[n] = support(a.points, -way.x, -way.y, -way.z);
        simplex.b[n] = support(b.points, way.x, way.y, way.z);
        const V3 &p = a.points[simplex.a[n]], &q = b.points[simplex.b[n]];
        const f32 x = p.x - q.x, y = p.y - q.y;
        const double z = p.z - q.z;
        const double along = z * way.z + y * way.y + x * way.x;
        if (along > 0) {
            const double projected = along * along;
            if (reach * size <= projected) {
                axis = {way.x, way.y, way.z};
                return Nearness::Apart;
            }
            if (later) {
                // PS2 0x1e19d0, HD 0x2c2878. Compare squared projections
                // divided by the squared axis lengths, without dividing.
                ++nearly;
                if (set && projected * bestSize > bestSquared * size) {
                    bestSquared = projected;
                    bestSize = size;
                    axis = {way.x, way.y, way.z};
                    out.depth = std::max(0x1p-20, margin - std::sqrt(along));
                    finish(simplex, set, a, b, out);
                }
                if (set && (along > size * threshold || nearly >= 8)) return Nearness::Touching;
                threshold = threshold * threshold;
            } else {
                axis = {way.x, way.y, way.z};
                if ((1.015625 * along > size && set) || ++nearly >= 16) {
                    out.depth = std::fabs(margin - std::sqrt(along));
                    finish(simplex, set, a, b, out);
                    return Nearness::Touching;
                }
            }
        }
        simplex.corner[n] = {x, y, z};
        const bool found = simplex.take(n, set, way);
        if (found) size = length(way);
        if (!found || set >= 15 || size <= (later ? 0x1p-14 : 0x1p-16) || ++rounds >= (later ? 32 : 65)) {
            if (later && bestSquared > 0) return Nearness::Touching;
            out.depth = margin;
            finish(simplex, set, a, b, out);
            return Nearness::Inside;
        }
    }
}

// HD 0x2c2878, PAL 0x1e19d0. Keep the best separating plane even
// when the next simplex contains the origin. The stopping threshold
// falls on every positive projection, including the first corner.
Nearness nearestLater(const Solid& a, const Solid& b, V3& axis, Nearest& out) {
    Simplex simplex;
    const f32 margin = a.margin + b.margin, reach = margin * margin;
    V3 way = axis;
    f32 best = 0, scale = 1, threshold = 0.984375;
    unsigned set = 0;
    int positive = 0;
    for (int round = 0; round < 32; ++round) {
        size_t n = 0;
        while (set >> n & 1) ++n;
        simplex.a[n] = support(a.points, -way.x, -way.y, -way.z);
        simplex.b[n] = support(b.points, way.x, way.y, way.z);
        const V3 corner = a.points[simplex.a[n]] - b.points[simplex.b[n]];
        const f32 along = dot(corner, way);
        if (along > 0) {
            const f32 size = squared(way), projection = along * along;
            if (projection >= f32(reach * size)) {
                axis = way;
                return Nearness::Apart;
            }
            ++positive;
            if (set && f32(projection * scale) > f32(best * size)) {
                best = projection;
                scale = size;
                axis = way;
                out.depth = std::max(0x1p-20, margin - std::sqrt(along));
                finish(simplex, set, a, b, out);
            }
            if (best > 0 && (along > f32(size * threshold) || positive >= 8)) return Nearness::Touching;
            threshold *= threshold;
        }
        simplex.corner[n] = corner;
        D3 next;
        if (!simplex.take(n, set, next) || set == 15) break;
        way = {next.x, next.y, next.z};
        if (squared(way) <= 0x1p-14) break;
    }
    if (best > 0) return Nearness::Touching;
    out.depth = margin;
    finish(simplex, set, a, b, out);
    out.onFace = out.onFirstFace = false;
    return Nearness::Inside;
}

}  // namespace rerun::physics
