// The burst of an explosion: swells in a moment, turned to whoever looks and rolled any way
#include "funcs/chance.h"
#include "funcs/pull.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct ExplosionFxShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float frequency = 0, damping = 0;  // +34, +38: of its soft body, as accelerations
    float from = 1, to = 1;            // +3c, +40: times its size
    float seconds = 1;                 // +44
    bool stops = false;                // +48: at `to`; else it goes on growing
    bool faces = false;                // +49
    float forward = 0;                 // +4c: so far towards the camera
    void load(world::Fields& f) override {
        f("m1_ffdKs", frequency), f("m1_ffdKd", damping);
        f("m1_startScale", from), f("m1_endScale", to), f("m1_effectTime", seconds);
        f("m1_clampEffect", stops), f("m1_orientToCamera", faces), f("m1_xOffset", forward);
    }
};

class ExplosionFx final : public world::Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xde580
        going_ = active;
        if (!active) return;
        const Shared& s = data();
        roll_ = aside(world.random) * static_cast<double>(3.1415927f);
        if (physics::SoftBody* body = world.space->softBodies().bend(*pack()->root().body)) {
            body->scale({s.from, s.from, s.from});
            spring(*body, {s.frequency, s.damping});
        }
        middle_ = worldPoint();
        began_ = world.time();
        pack()->hidden = false;
    }

    void step() override {  // 0xde780
        physics::SoftBody* body = going_ ? world.space->softBodies().bend(*pack()->root().body) : nullptr;
        if (!body) return;
        const Shared& s = data();
        double part = (static_cast<double>(world.time()) - began_) / s.seconds;
        if (s.stops) part = part >= 1.0 ? 1.0 : part <= 0.0 ? 0.0 : static_cast<float>(part);
        const f32 size = part * (static_cast<double>(s.to) - s.from) + s.from;
        body->scale({size, size, size});
    }

    // The original turns the pack itself, before each view that draws it (0xde660), and all others see it as the last one had it; here each view
    // turns its own (view::turnedToEye). What is left of it for the game: to be put somewhere stops the pack
    void drawn() override {
        if (going_ && data().faces) pack()->setPlace(pack()->root().place(), false);
    }
    void show(world::Picture& picture) const override {
        if (going_ && data().faces) picture.facing.push_back({pack()->id, roll_, middle_, data().forward});
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(going_), h.add(began_), h.add(roll_), h.add(middle_);
    }

private:
    using Shared = ExplosionFxShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    bool going_ = false;  // +14
    float began_ = 0;     // +18
    f32 roll_;            // +1c
    V3 middle_;           // +20
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_ExplosionFx, rerun::funcs::ExplosionFxShared, rerun::funcs::ExplosionFx);
}
