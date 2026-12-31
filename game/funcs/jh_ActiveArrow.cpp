// Something thrown that flies with its nose ahead, like an arrow
#include "physics/constraints.h"
#include "physics/space.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float turning = 0;     // +34
    bool instant = false;  // +38
    void load(Fields& f) override { f("m1_orientSpeed", turning), f("m1_instant", instant); }
};

class ActiveArrow final : public Func {
public:
    using Func::Func;
    void step() override {  // 0x10b670
        physics::Frame& root = *pack()->root().body;
        const V3& way = root.speed.linear;
        if (!(way.x * way.x + way.y * way.y + way.z * way.z > 0)) return;
        const Shared& s = static_cast<const Shared&>(*shared);
        if (s.instant) return void(pack()->body->place.turn = physics::along(way));
        V3 there = way;
        physics::normalize(there);
        const double strength = static_cast<double>(physics::wholeBody(root).bundledInertia) * s.turning;
        world.space->push(root, {{}, physics::axisAngle(physics::turnOver(root.pose.turn, physics::along(there))) * strength});
    }
};

}  // namespace

RERUN_FUNC(jh_ActiveArrow, Shared, ActiveArrow);

}  // namespace rerun::world
