// Breaks off when something heavy runs into it fast enough: cactus arms, signs, targets, parts of cars
#include <algorithm>

#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> sound;                 // +34
    float liesFor = 0, slowest = 0;    // +3c: seconds, or up to a quarter less; +40
    void load(Fields& f) override { f("detachSound", sound), f("detachLifeTime", liesFor), f("speedThreshold", slowest); }
};

struct Detachable : Func {
    using Func::Func;

    void packActive(bool active) override {  // 0x60320: when it has gone it is ready for its next life
        if (active) return;
        sendSwitch(*this, 1);
        if (Func* lines = pack()->find("dwSpeedLiner", false)) sendSwitch(*lines, 0);
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0x60550
        const auto& s = static_cast<const Shared&>(*shared);
        const double heavy = physics::wholeBody(*c.other).bundledMass;
        if (c.speed < s.slowest || heavy <= 128 || heavy * c.speed < 8192) return physics::Answer::Go;
        Pack& own = *pack();
        Frame& root = own.root();
        if (!own.isRoot()) own.detachLater(false);
        else if (!world.space->loosen(*own.body)) return physics::Answer::Go;
        world.space->wakeNeighbours(*own.body);
        if (own.body->contactClass == 3) world.space->setContactClass(*own.body, 2);
        const double fast = std::min<double>(c.speed, 32);
        // Only the frame's own speed. One that stood by itself has taken its joint's before, so it falls; the original does the same
        root.body->speed = {{fast * c.normal.x, fast * c.normal.y, fast * c.normal.z}, {}};
        if (const auto* sound = dynamic_cast<const Resource*>(s.sound.get())) world.hear(*this, {&sound->data, c.middle, {}});
        if (Func* lines = own.find("dwSpeedLiner", false)) sendSwitch(*lines, 1);
        if (own.shared->brittle > 1) {
            world.raise({14, &own, &root, {root.place(), root.speed(), nullptr, nullptr}, 0});
            Pack& by = *c.other->pack->owner->rootPack();
            if (by.driven) by.notes.get<DriverCues>().bits |= DriverCues::kBrokeSomething;
        }
        if (s.liesFor > 0) {
            const double part = world.random.next() * static_cast<double>(7.629627e-06f) + 0.75;
            // PS2 0x2976f0: up to four seconds it bursts then, else it lies about
            const bool bursts = world.setup.rules.overdrive() && s.liesFor <= 4;
            world.after(static_cast<float>(part * s.liesFor), {[](World&, Object* object, int now) {
                auto& pack = *static_cast<Pack*>(object);
                if (now && pack.active) pack.burst();
                if (!now) pack.fade();
            }, &own, bursts});
        }
        sendSwitch(*this, 0);
        return physics::Answer::Stop;
    }
};

}  // namespace
RERUN_FUNC(dwDetachable, Shared, Detachable);
}  // namespace rerun::world
