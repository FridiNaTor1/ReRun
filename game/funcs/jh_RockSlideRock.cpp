// A rock of the slide in DS2 (0xd9b80): it flattens a car that it falls onto. One that somebody lifts over the controller sets the slide off.
#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/flatten.h"
#include "funcs/rock_slide.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float helpless = 0, fast = 0;  // +34, +38
    V3 shake;                      // +3c
    void load(Fields& f) override { f("m1_disableCarTime", helpless), f("m1_minHitSpeed", fast), f("m1_flattenRumble", shake); }
};

struct Rock final : Func {
    using Func::Func;
    bool on = false;         // +14
    Weak<Func> controller;   // +18

    void state(StateHash& h) const override { Func::state(h), h.add(on), h.add(controller); }

    void packActive(bool active) override {
        if (active) world.after(0, {[](World&, Object* self, int) { static_cast<Rock*>(self)->begin(); }, this, 0});
        else on = false;
    }

    physics::Answer contact(const physics::Contact& c) override {
        const Ref<Func> found = controller.get();
        if (!on || !found || !found->acts()) return physics::Answer::Go;
        auto& slide = dynamic_cast<funcs::RockSlide&>(*found);
        if (slide.ready() && found->worldPoint().z < worldPoint().z) {
            slide.release();
            return Func::contact(c);
        }
        Pack& car = *c.other->pack->owner->rootPack();
        if (car.kind() == 6) hit(car, *found, slide, c);
        return Func::contact(c);
    }

private:
    void begin() {  // 0xd9de0
        if (packInactive) return;
        on = true;
        const auto own = funcs::targetNumbers(*pack());
        if (!own) return;
        for (const Ref<Pack>& each : world.active) {
            Func* one = each->find("jh_RockSlideController", false);
            if (const auto* slide = dynamic_cast<const funcs::RockSlide*>(one); slide && slide->holds(own->first, own->second)) controller = one;
        }
    }

    void hit(Pack& car, const Func& found, const funcs::RockSlide& slide, const physics::Contact& c) {
        if (!world.setup.rules.overdrive() && funcs::shielded(car)) return;  // the later versions leave that to the blow, which shows the shield
        const auto& s = static_cast<const Shared&>(*shared);
        const V3 own = worldSpeed().linear, its = car.root().speed().linear;
        const double least = static_cast<double>(s.fast) * s.fast;
        const double x = static_cast<double>(own.x) - its.x, y = static_cast<double>(own.y) - its.y, z = static_cast<double>(own.z) - its.z;
        if (!(least < own.z * own.z + own.y * own.y + own.x * own.x) || !(least < z * z + y * y + x * x)) return;
        if (world.setup.rules.overdrive()) {  // PS2 0x2f9c70, DS2 controller 41
            if (car.root().place().position.z >= worldPoint().z) return;
            Func* cause = found.pack()->find("dwKillCommentary", false);
            funcs::impact(car, {0.4, 15, slide.killer(), cause, false, false, physics::Pose{c.otherPoint, physics::bringZ(c.normal)}}, -c.normal, 1, 1);
            world.shakePad(&car, s.shake.x, s.shake.y, s.shake.z, 8);
            return;
        }
        using Control = physics::CarControl;
        if (funcs::Car* one = funcs::carOf(car)) one->takeOver(s.helpless, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        const V3 here = worldPoint(), there = car.root().place().position;
        if (!(there.z < here.z)) return;
        funcs::flatten(car, here - there, 2.5f, slide.killer(), found.pack()->find("dwKillCommentary", false), slide.points());
        world.shakePad(&car, s.shake.x, s.shake.y, s.shake.z, 8);
    }
};

}  // namespace

RERUN_FUNC(jh_RockSlideRock, Shared, Rock);

}  // namespace rerun::world
