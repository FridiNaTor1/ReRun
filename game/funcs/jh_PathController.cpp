// The way along the paths of a pack.
#include <algorithm>
#include <cmath>
#include <limits>

#include "funcs/arena.h"
#include "funcs/path_controller.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

void SharedPathController::load(Fields& f) {
    f("m1_useTargetedPath", ofTarget);
    f("m1_targetGroupId", group);
    f("m1_targetNumber", number);
    f("m1_2dDistances", flat);
}

void PathController::load(Fields& f) { f("m0_pathPack", own); }

void PathController::state(StateHash& h) const {
    Func::state(h);
    h.add(ready);
    h.add(round);
    h.add(static_cast<uint32_t>(paths.size()));
    h.add(stepLength);
    h.add(index);
    h.add(part);
}

void PathController::packActive(bool active) {  // 0xfd170
    if (active) world.after(0, {[](World&, Object* self, int) { static_cast<PathController*>(self)->find(); }, this, 0});
    else clear();
}

void PathController::clear() {
    ready = false;
    pack_ = {};
    paths.clear();
}

void PathController::find() {
    const auto& s = static_cast<const SharedPathController&>(*shared);
    pack_ = {};
    kind = 0;
    stepLength = 0.1f;
    index = 0;
    part = 0;
    if (!s.ofTarget) {
        if (auto* of = as<Pack>(own.get())) take(of);
    } else if (const Func* target = funcs::findTarget(world, s.group, s.number)) {
        take(target->pack());
    }  // the original falls over a target that is not there
}

void PathController::take(Pack* pack) {
    pack_ = pack;
    paths.clear();
    ready = false;
    for (const Ref<Func>& func : pack->funcs) {
        auto* first = dynamic_cast<Path*>(func.get());
        if (!first || !first->from || !first->to) continue;
        paths.emplace_back(first);
        // At each gate the first path that is not the one it came by
        round = false;
        for (;;) {
            const Path* last = paths.back().get();
            const CheckPoint* gate = last->to.get();
            Path* next = nullptr;
            if (gate)
                for (const Weak<Object>& out : gate->pathsOut)
                    if (out.get() != last && (next = dynamic_cast<Path*>(out.get()))) break;
            if (!next) break;
            // Back at the first it goes round. The original goes on for ever when paths lead round but not to the first; the disc has none
            const auto known = std::find(paths.begin(), paths.end(), next);
            if (known != paths.end()) {
                round = known == paths.begin();
                break;
            }
            paths.emplace_back(next);
        }
        ready = true;
        return;
    }
}

// The later versions cut off the fraction where the Xbox's conversion goes to the nearest whole number (PS2 0x30bb30, HD 0x158d70). So seek() stays on a
// path for its second half and up to half its length beyond its end, then goes on in the middle of the next one: their wisps swing out at the ends.
int32_t PathController::whole(double number) const { return world.setup.rules.overdrive() ? static_cast<int32_t>(number) : funcs::whole(number); }

void PathController::advance(double by) {  // PS2 0x2c3b10
    const double to = by + part;
    part = static_cast<float>(to);
    int32_t on = 0;
    if (to >= 1.0) {
        on = whole(to);  // on the Xbox `part` may be below 0 until the next step
        index += on;
        part = static_cast<float>(to - on);
    } else if (to < 0.0) {
        on = whole(to - 1.0);
        index += on;
        part = static_cast<float>(to - (on + 1));
    }
    if (index >= count()) {
        if (!round) index = count() - 1, part = 1;
        else index = 0;
    } else if (index < 0) {
        if (round) index = count() - 1;
        else index = 0, part = 0;
    }
}

void PathController::seek(float ofAll) {
    if (!(ofAll > 0)) {
        index = 0, part = 0;
    } else if (ofAll >= 1) {
        index = count() - 1, part = 1;
    } else {
        const double at = static_cast<double>(count()) * ofAll;
        index = whole(at - 0.5);
        part = static_cast<float>(at - index);
    }
}

physics::Pose PathController::place() const {
    const physics::AxesPlace at = paths.at(static_cast<size_t>(index))->place(part);
    return {at.position, physics::turnOf(at.axes)};
}

PathController::Nearest PathController::nearest(const V3& to) const {
    const bool flat = static_cast<const SharedPathController&>(*shared).flat;
    f32 best = std::numeric_limits<float>::max();
    Nearest out;
    V3 from, end;
    for (size_t i = 0; i < paths.size(); i++) {
        const Path& path = *paths[i];
        if (path.data().flags[3] != kind) continue;
        const V3 a = path.from->worldPoint(), b = path.to->worldPoint(), way = b - a;
        double x = static_cast<double>(to.x) - a.x, y = static_cast<double>(to.y) - a.y, z = static_cast<double>(to.z) - a.z;
        const f32 along = (z * way.z + y * way.y + x * way.x) / (static_cast<double>(way.x) * way.x + static_cast<double>(way.y) * way.y + static_cast<double>(way.z) * way.z);
        if (along > 0.0f && along < 1.0f) {
            const f32 px = static_cast<double>(way.x) * along + a.x, dz = static_cast<double>(way.z) * along, pz = static_cast<double>(dz) + a.z;
            x = static_cast<double>(to.x) - px;
            y = to.y - (static_cast<double>(way.y) * along + a.y);
            z = static_cast<double>(to.z) - pz;
        } else if (!(along <= 0.0f)) {  // also for two gates at one place
            x = static_cast<double>(to.x) - b.x, y = static_cast<double>(to.y) - b.y, z = static_cast<double>(to.z) - b.z;
        }
        const f32 sideways = y, up = z;
        double far = x * x + static_cast<double>(sideways) * sideways;
        if (!flat) far = static_cast<double>(up) * up + x * x + static_cast<double>(sideways) * sideways;
        if (!(far < best)) continue;
        best = far;
        out.index = static_cast<int32_t>(i);
        from = a, end = b;
    }
    const V3 way = end - from;
    const double y = static_cast<double>(end.y) - from.y;
    const double one = 1.0 / std::sqrt(y * y + static_cast<double>(way.z) * way.z + static_cast<double>(way.x) * way.x);
    const f32 ux = way.x * one, uy = way.y * one;
    const double uz = way.z * one;
    const double there = to.z * uz + static_cast<double>(to.y) * uy + static_cast<double>(ux) * to.x;
    const double start = static_cast<double>(ux) * from.x + uz * from.z + static_cast<double>(uy) * from.y;
    const double length = static_cast<double>(ux) * ux + static_cast<double>(uy) * uy + uz * uz;
    out.part = static_cast<float>(-((start - there) / length) * one);
    if (out.part < 0) out.part = 0;
    else if (out.part > 1) out.part = 1;
    const physics::AxesPlace at = paths.at(static_cast<size_t>(out.index))->place(out.part);
    out.place = {at.position, physics::turnOf(at.axes)};
    return out;
}

float PathController::partOfAll(const Nearest& at) const { return static_cast<float>((static_cast<double>(at.index) + at.part) / count()); }

physics::Pose PathController::next() {
    advance(stepLength);
    return place();
}

RERUN_FUNC(jh_PathController, SharedPathController, PathController);

}  // namespace rerun::world
