// A corral of fences, which are all packs marked as the target with two numbers (jh_DumbTarget).
#include "funcs/arena.h"
#include "funcs/corral.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t group = 0, number = 0;  // +34, +38
    void load(Fields& f) override { f("m1_fenceTargetGroupId", group), f("m1_fenceTargetNumber", number); }
};

bool stands(const Corral::Fence& fence) { return fence.pack && fence.pack->active; }

}  // namespace

void Corral::packActive(bool active) {  // 0xdbd30
    on = active;
    if (!active) return fences.clear();
    whole = true;
    const auto& s = static_cast<const Shared&>(*shared);
    for (Pack* pack : funcs::findTargets(world, s.group, s.number)) fences.push_back({pack, pack->root().place()});
}

void Corral::step() {  // 0xdb6a0
    if (!on || world.ticks() & 0x1f) return;
    whole = true;
    for (const Fence& fence : fences) whole = whole && stands(fence);
}

bool Corral::inside(const V3& point) const {
    for (const Fence& fence : fences) {
        const V3 way = point - fence.place.position, front = physics::axisX(fence.place.turn);
        if (front.z * way.z + front.y * way.y + way.x * front.x > 0.0) return false;
    }
    return true;
}

V3 Corral::gap(const V3& from) const {
    V3 out;
    const Fence* found = nullptr;
    f32 best = 0;
    for (const Fence& fence : fences) {
        if (stands(fence)) continue;  // the original falls over a fence whose pack is no longer there at all
        const V3& at = fence.place.position;
        const f32 x = from.x - at.x, z = from.z - at.z;
        const double y = from.y - at.y, off = y * y + x * x + z * z;
        if (found && !(off < best)) continue;
        found = &fence, best = off, out = at;
    }
    return out;
}

void Corral::state(StateHash& h) const {
    Func::state(h);
    h.add(on), h.add(whole);
    for (const Fence& fence : fences) h.add(fence.pack), h.add(fence.place);
}

RERUN_FUNC(jh_KOCorralController, Shared, Corral);

}  // namespace rerun::world
