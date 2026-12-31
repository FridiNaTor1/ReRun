// Surfaces near a point or segment for later stunts and camera motion (HD 0x27e400, 0x27ed28, 0x27dbcc, 0x1e2fc0).
#include "physics/nearest.h"
#include "physics/simulation.h"

#include <algorithm>

namespace rerun::physics {
namespace {

// PAL 0x1ac420 starts the search along the least overlap of the three axes.
V3 sweepAxis(const Extent& a, const Extent& b) {
    V3 axis;
    f32 best;
    for (size_t i = 0; i < 3; ++i) {
        const f32 forward = b.low[i] - a.high[i], back = a.low[i] - b.high[i];
        if (i && std::max(forward, back) <= best) continue;
        best = std::max(forward, back);
        axis = {};
        axis[static_cast<int>(i)] = forward > back ? 1 : -1;
    }
    return axis;
}

}  // namespace

std::vector<Near> Simulation::around(const V3& at, double radius, const V3* from) {
    static const Shape kPoint;
    Solid ball, start;
    ball.shape = &kPoint;
    if (from) {
        ball.points.push_back(*from);
        start.shape = &kPoint;
        start.points.push_back(*from);
        start.margin = radius;
        start.measure();
    }
    ball.points.push_back(at);
    ball.margin = radius;
    ball.measure();
    std::vector<Near> out;
    ground_.meeting(ball.extent, [&](Solid& solid) {
        if (solid.shape->flags & Shape::kPlain) return;
        const Pack* top = solid.frame->pack;
        while (!top->isRoot()) top = top->root().parent->pack;
        if ((top->contactClass & 3) != 3 || (top->kind != 1 && top->kind != 2)) return;
        V3 axis = from ? sweepAxis(ball.extent, solid.extent) : V3(0, 0, 1);
        Nearest found;
        Nearness how = from ? nearestLater(ball, solid, axis, found) : nearest(ball, solid, axis, found);
        if (how == Nearness::Apart) return;
        // PAL 0x1ac420. The sweep finds the solids. Ask again at the
        // starting end for the plane facing the eye before the move.
        if (from) {
            start.margin = 256 - solid.margin;
            how = nearestLater(start, solid, axis, found);
            if (how == Nearness::Apart) return;
            // Inside the hull, separate the original extents (HD 0x263da0).
            if (how == Nearness::Inside) axis = sweepAxis(solid.extent, start.extent);
        }
        V3 way = at - found.b;
        if (from || how == Nearness::Inside || squared(way) == 0) way = axis;
        normalize(way);
        const V3 point = found.b + way * solid.margin;
        out.push_back({way, point, from ? radius + dot(point - *from, way) : double(found.depth), found.onFace && how != Nearness::Inside});
    });
    return out;
}

}  // namespace rerun::physics
