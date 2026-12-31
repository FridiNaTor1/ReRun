// The seven flames of the rocket booster: as long and as wide as it pushes, flickering
#include <array>
#include <vector>

#include "funcs/chance.h"
#include "funcs/weapon.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct BoosterFxShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float delay = 0;                          // +34: after it was taken
    std::string flame;                        // +38
    int32_t signal = 0;                       // +40: how much it pushes, 0 to 1
    float shortest = 0, longest = 0, anyLonger = 0;    // +44, +48, +4c
    float thinnest = 0, widest = 0, anyWider = 0;      // +50, +54, +58
    float slowest = 0, fastest = 0;           // +5c, +60: how they spin
    std::array<V3, 7> places;                 // +64
    void load(world::Fields& f) override {
        f("m1_preInitDelay", delay), f("m1_flamePid", flame), f("m1_thrustInSignalId", signal), f("m1_minLength", shortest), f("m1_maxLength", longest);
        f("m1_lengthOffset", anyLonger), f("m1_minWidth", thinnest), f("m1_maxWidth", widest), f("m1_widthOffset", anyWider);
        f("m1_minFlameSpinSpeed", slowest), f("m1_maxFlameSpinSpeed", fastest);
        f("m1_flameLc0", places[0]), f("m1_flameLc1", places[1]), f("m1_flameLc2", places[2]), f("m1_flameLc3", places[3]);
        f("m1_flameLc4", places[4]), f("m1_flameLc5", places[5]), f("m1_flameLc6", places[6]);
    }
};

class BoosterFx final : public world::Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xdd840
        if (active) {
            world.after(data().delay, {&light, this, 0});
        } else if (burns_) {  // 0xdd790
            world.forget(this, &light);
            burns_ = false;
            for (const auto& flame : flames_)
                if (flame && flame->active) flame->detachLater(true);
            flames_.clear();
        }
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xdd560
        if (message.kind == world::MessageKind::Damage)
            if (const int state = static_cast<const world::Damage&>(message).newState; state == (frozen_ ? 0 : 4)) {  // 0xdd500, 0xdd530
                frozen_ = !frozen_;
                for (const auto& flame : flames_)
                    if (flame) flame->hidden = frozen_;
            }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xdd3a0
        if (!burns_ || frozen_) return;
        const Shared& s = data();
        const float in = s.signal >= 0 && s.signal <= 3 ? pack()->signals[static_cast<size_t>(s.signal)] : 0;
        const double part = in < 1 ? in > 0 ? in : 0 : 1;
        const f32 wide = (static_cast<double>(s.widest) - s.thinnest) * part + s.thinnest, length = (static_cast<double>(s.longest) - s.shortest) * part + s.shortest;
        for (const auto& flame : flames_) {
            physics::SoftBody* body = flame ? world.space->softBodies().bend(*flame->root().body) : nullptr;
            if (!body) continue;
            const f32 width = any(s.anyWider) + wide;
            body->scale({width, width, any(s.anyLonger) + length});
        }
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(burns_), h.add(frozen_);
        for (const auto& flame : flames_) h.add(flame);
    }

private:
    using Shared = BoosterFxShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    double any(double most) const { return world.random.next() * most * static_cast<double>(3.051851e-05f); }

    static void light(world::World& world, Object* object, int) {  // 0xdd5c0
        auto* self = static_cast<BoosterFx*>(object);
        if (self->packInactive) return;
        const Shared& s = self->data();
        self->burns_ = true, self->frozen_ = false;
        const physics::Motion speed = self->worldSpeed();
        const physics::Frame& on = *self->frame->body;
        const physics::Q4 turn = self->worldPlace().turn, seen = turnFromTo(on.pose.turn, turn);
        const f32 faster = static_cast<double>(s.fastest) - s.slowest;
        for (const V3& place : s.places) {
            const V3 there = softPoint(on, place);
            const V3 back = softPointBack(on, there);
            const world::Ref<world::Pack> flame = throwBatch(world, s.flame, {there, turn}, speed);
            if (!flame) return;
            flame->attachLater(*self->frame, {back, seen});
            flame->setSignal(1, f32(self->any(faster) + s.slowest).value());
            self->flames_.emplace_back(flame.get());
        }
    }

    bool burns_ = false, frozen_ = false;             // +14, +15
    std::vector<world::Weak<world::Pack>> flames_;    // +18
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_RocketBoosterFx, rerun::funcs::BoosterFxShared, rerun::funcs::BoosterFx);
}
