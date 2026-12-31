#include "world/roads.h"

#include <algorithm>
#include <map>

#include "funcs/path.h"
#include "physics/soft_body.h"
#include "world/world.h"

namespace rerun::world {

using physics::AxesPlace;
using physics::f32;
using physics::V3;

namespace {

AxesPlace axesPlace(const physics::Pose& p) { return {p.position, {physics::axisX(p.turn), physics::axisY(p.turn), physics::axisZ(p.turn)}}; }

AxesPlace gate(const CheckPoint& at, const V3& way) {
    AxesPlace out = axesPlace(at.worldPlace());
    out.axes[0] = way;
    return out;
}

}  // namespace

RoadPiece::RoadPiece(f32 along, const AxesPlace& from, const AxesPlace& to) : length(along), inverse(1.0 / along) {
    const Curve curve(from.position, to.position, from.axes[0], to.axes[0]);
    still = {curve.c[0], {curve.c[2], from.axes[1], from.axes[2]}};
    moving = {curve.c[1], {curve.c[3], to.axes[1] - from.axes[1], to.axes[2] - from.axes[2]}};
}

RoadPiece::RoadPiece(const Path& path) : RoadPiece(path.along, gate(*path.from, path.curveWays()[0]), gate(*path.to, path.curveWays()[1])) {}

V3 RoadPiece::place(const V3& p) const {
    const double exact = inverse * p.x;
    const f32 t = exact;
    const V3 at{exact * t, p.y, p.z};
    const V3 a = physics::point(still, at), b = physics::point(moving, at);
    return {b.x * t + a.x, b.y * t + a.y, b.z * t + a.z};
}

AxesPlace RoadPiece::place(const AxesPlace& p) const {
    // The ways are measured, from a point a 64th of the piece further on
    const f32 step = length * 0.015625, inverseStep = 1.0 / step;
    AxesPlace out;
    out.position = place(p.position);
    for (size_t i = 0; i < 3; i++) {
        const V3& way = p.axes[i];
        const f32 up = step * way.z;
        const V3 there = place(V3{step * way.x + p.position.x, step * way.y + p.position.y, up + p.position.z});
        const f32 higher = there.z - out.position.z;
        out.axes[i] = {(there.x - out.position.x) * inverseStep, (there.y - out.position.y) * inverseStep, higher * inverseStep};
    }
    return out;
}

template <typename T>
const RoadPiece& Road::pieceAt(T& along) const {
    size_t i = 0;
    for (; i + 1 < pieces.size() && along > pieces[i].length; i++) along = along - pieces[i].length;
    if (along > pieces[i].length) along = pieces[i].length;
    return pieces[i];
}

V3 Road::place(V3 p) const {
    double along = p.x;
    const RoadPiece& piece = pieceAt(along);
    p.x = along;
    return piece.place(p);
}

AxesPlace Road::place(AxesPlace p) const {
    const RoadPiece& piece = pieceAt(p.position.x);
    return piece.place(p);
}

std::vector<Road> joinRoads(World& world) {
    std::vector<Path*> begins;
    std::map<uint8_t, uint8_t> parts;
    for (const Ref<Pack>& pack : world.level->packs)
        for (const Ref<Func>& func : pack->funcs) {
            auto* path = dynamic_cast<Path*>(func.get());
            if (!path || !path->from || !path->to || !path->road || !path->roadBegins) continue;
            path->roadPart = parts[path->road]++;
            begins.push_back(path);
        }
    std::vector<Road> roads;
    for (Path* const begin : begins) {
        Road& road = roads.emplace_back();
        road.number = begin->road, road.part = begin->roadPart;
        std::vector<const Path*> seen;
        for (Path* path = begin; path;) {
            path->roadPart = road.part;
            seen.push_back(path);
            road.length = road.pieces.emplace_back(*path).length + road.length;
            const CheckPoint& end = *path->to;
            path = nullptr;
            for (const Weak<Object>& out : end.pathsOut) {
                auto* next = dynamic_cast<Path*>(out.get());
                if (!next || std::find(seen.begin(), seen.end(), next) != seen.end()) continue;
                if (!next->from || !next->to || next->road != road.number || next->roadBegins) continue;
                path = next;
                break;
            }
        }
    }
    return roads;
}

void placeAlong(World& world, const std::vector<Road>& roads) {
    for (const Level::Along& thing : world.level->along) {
        Pack* pack = thing.pack.get();
        // The original finds them in a table, where the last with the same numbers stands
        const auto road = std::find_if(roads.rbegin(), roads.rend(), [&](const Road& r) { return r.number == thing.road && r.part == thing.part; });
        if (!pack || road == roads.rend()) continue;
        AxesPlace at{thing.at, {V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}}};
        at.position.x = std::min(at.position.x, road->length);
        AxesPlace place = road->place(at);
        physics::straighten(place.axes, 0, 2);
        if (pack->active) pack->setPlace({place.position, physics::turnOf(place.axes)}, true);

        // Its corners go where the road has them
        physics::SoftBody& soft = world.space->softBodies().force(*pack->root().body);
        physics::SoftPoints corners = soft.points({0, physics::SoftForm::Cubic});
        for (V3& corner : corners.at) corner = physics::pointBack(place, road->place(V3{at.position.x + corner.x, at.position.y + corner.y, at.position.z + corner.z}));
        soft.setPoints(corners);
        soft.coefficients();
        soft.keeps = true;
        if (soft.moving()) soft.setMoving(false);
    }
    world.level->along.clear();
}

}  // namespace rerun::world
