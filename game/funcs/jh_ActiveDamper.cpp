// Slows down whatever its frame does, along the axes of the world or its own.
#include "funcs/arena.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    V3 linear, angular;  // +34, +40
    bool own = false;    // +4c: along its own axes
    void load(Fields& f) override {
        f("m1_linearDamping", linear);
        f("m1_angularDamping", angular);
        f("m1_localToFrame", own);
    }
};

struct ActiveDamper final : Func {
    using Func::Func;
    void step() override {  // 0x10b390
        const auto& s = static_cast<const Shared&>(*shared);
        V3 linear = s.linear, angular = s.angular;
        if (s.own) {
            const physics::Q4 turn = worldPlace().turn;
            linear = physics::rotate(turn, linear);
            angular = physics::rotate(turn, angular);
        }
        funcs::dampen(*world.space, *frame->body, linear, angular);
    }
};

}  // namespace

RERUN_FUNC(jh_ActiveDamper, Shared, ActiveDamper);

}  // namespace rerun::world
