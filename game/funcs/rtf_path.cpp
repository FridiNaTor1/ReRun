// A curve from one gate to the next, and the list of those that run.
#include <algorithm>

#include "funcs/path.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

Curve::Curve(const V3& from, const V3& to, const V3& way0, const V3& way1) {
    // What the original keeps in the register and what it stores is not the same for all three
    const f32 x = (to.x - from.x) - way0.x;
    const double y = (to.y - from.y) - way0.y, z = f32(to.z - from.z) - way0.z;
    const V3 turn = way1 - way0;
    c[0] = from;
    c[1] = way0;
    c[2] = {x * 3.0 - turn.x, f32(y * 3.0) - turn.y, f32(z * 3.0) - turn.z};
    c[3] = {turn.x - f32(x + x), turn.y - f32(y + y), turn.z - (z + z)};
}

void Curve::at(float part, V3& place, V3& way) const {
    const double t = part, t2 = t * t, t3 = t * t2;
    for (int i = 0; i < 3; i++) {
        place[i] = t * c[1][i] + t3 * c[3][i] + t2 * c[2][i] + c[0][i];
        const double half = t * c[2][i];
        way[i] = t2 * c[3][i] * 3.0 + (half + half) + c[1][i];
    }
}

V3 Curve::place(float part) const {
    const double t = part, t2 = t * t, t3 = t2 * t;
    V3 out;
    for (int i = 0; i < 3; i++) out[i] = t3 * c[3][i] + t2 * c[2][i] + t * c[1][i] + c[0][i];
    return out;
}

Curve::Spot Curve::nearest(const V3& point, int pieces) const {
    const double size = 1.0 / pieces;
    f32 best = 3.4028235e38f;
    Spot found;
    for (int i = 0; i < pieces; i++) {
        const double begin = i * size, end = (i + 1) * size;
        double t = (begin + end) * 0.5, x = 0;
        V3 on, way, d;
        for (int k = 0; k < 8; k++) {
            at(static_cast<float>(t), on, way);
            x = on.x - point.x;
            d = {x, on.y - point.y, on.z - point.z};
            double next = t - (way.z * d.z + way.x * x + way.y * d.y) / (way.x * way.x + way.y * way.y + way.z * way.z);
            if (next < begin) next = begin;
            else if (next > end) next = end;
            if (next == t) break;
            t = next;
        }
        const double off = x * x + d.y * d.y + d.z * d.z;
        if (off < best) best = off, found = {on, t};
    }
    return found;
}

void SharedPath::load(Fields& f) {
    for (uint16_t i = 0; i < 4; i++) flags[i] = f.byte(static_cast<uint16_t>(0x34 + i));
    cost = f.word(0x38);
}

void Path::load(Fields& f) {
    length = f.number(0x14);
    along = f.number(0x18);
    road = f.byte(0x1c);
    roadPart = f.byte(0x1d);
    roadBegins = f.byte(0x1e);
    number1f = f.byte(0x1f);
    from = as<CheckPoint>(f.reference(0x20));
    to = as<CheckPoint>(f.reference(0x24));
}

void Path::state(StateHash& h) const {
    Func::state(h);
    h.add(roadPart);
}

// 0x1bd2e0
void Path::runs(bool on) {
    if (!on) {
        const auto found = std::find_if(world.paths.begin(), world.paths.end(), [&](const Weak<Func>& p) { return p == this; });
        if (found != world.paths.end()) world.paths.erase(found);
    } else if (from && to && data().flags[1] != 3) {
        world.paths.emplace_back(this);
    }
}

std::array<V3, 2> Path::curveWays() const {
    const physics::Pose a = from->worldPlace(), b = to->worldPlace();
    if (data().flags[2]) {
        const V3 way = b.position - a.position;
        return {way, way};
    }
    const double pull0 = static_cast<double>(from->data().pull) * length * 64.0;
    const f32 pull1 = static_cast<double>(to->data().pull) * length * 64.0;
    return {physics::axisX(a.turn) * pull0, physics::axisX(b.turn) * pull1};
}

Curve Path::curve() const {
    const std::array<V3, 2> ways = curveWays();
    return {from->worldPlace().position, to->worldPlace().position, ways[0], ways[1]};
}

physics::AxesPlace Path::place(float part) const {
    const physics::Pose a = from->worldPlace(), b = to->worldPlace();
    // Bent even when it is marked as straight
    const double pull0 = static_cast<double>(from->data().pull) * length * 64.0;
    const f32 pull1 = static_cast<double>(to->data().pull) * length * 64.0;
    const Curve curve(a.position, b.position, physics::axisX(a.turn) * pull0, physics::axisX(b.turn) * pull1);
    const V3 up = physics::axisZ(a.turn);
    V3 turn;
    physics::turnBetween(up, physics::axisZ(b.turn), turn);
    physics::AxesPlace out;
    curve.at(part, out.position, out.axes[0]);
    out.axes[2] = physics::rotate(physics::turnFrom(turn * static_cast<double>(part)), up);
    physics::straighten(out.axes, 0, 2);
    return out;
}

bool placeOnWay(const Pack& pack, float at, V3& place, V3& way) {
    const auto pathOf = [](const CheckPoint& gate, size_t i) { return dynamic_cast<const Path*>(gate.pathsOut[i].get()); };
    const Path* path = nullptr;
    for (const Ref<Func>& func : pack.funcs)
        if (const auto* gate = dynamic_cast<const CheckPoint*>(func.get()); gate && gate->pathsOut.size() == 1)
            if (const Path* one = pathOf(*gate, 0); one && one->from.get() == gate) {
                path = one;
                break;
            }
    place = way = {};
    if (!path) return false;
    double left = at;
    while (left > path->length && path->to->pathsOut.size() != 1) {
        left -= path->length;
        const Path* next = pathOf(*path->to, 0);
        path = next == path ? pathOf(*path->to, 1) : next;
    }
    const f32 here = left, one = 1.0 / path->length;
    path->curve().at(f32(one * here), place, way);
    way = way * one;
    return here >= 0 && here <= path->length;
}

RERUN_FUNC(rtf_path, SharedPath, Path);

}  // namespace rerun::world
