// A target that is hit from its front: messages, a signal, and out of the way for a while.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;           // +34: 0 to 3 for signals 1 to 4
    float whenHit = 0, back = 0;  // +38, +3c
    float seconds = 0;            // +40
    MessageList messages;         // +44
    void load(Fields& f) override {
        f("m1_signalId", signal);
        f("m1_signalOnCollision", whenHit);
        f("m1_signalOnReset", back);
        f("m1_disableTime", seconds);
        f("m1_collisionMessages", messages);
    }
    int number() const { return signal >= 0 && signal <= 3 ? signal + 1 : 0; }  // 0x570a0
};

struct TargetMessenger final : Func {
    using Func::Func;
    MessageList messages;  // +14
    void load(Fields& f) override { f("l0_collision_messages", messages); }

    physics::Answer contact(const physics::Contact& c) override {  // 0x57170
        if (c.speed <= 1.0) return physics::Answer::Go;
        Pack& own = *pack();
        const physics::Frame& root = *own.root().body;
        if (!root.still) return physics::Answer::Go;
        const physics::V3 front = physics::axisX(root.pose.turn);
        // The later versions take a hit on the edge as well (PS2 0x2a39a0)
        if (front.x * c.normal.x + front.y * c.normal.y + front.z * c.normal.z >= (world.setup.rules.overdrive() ? 0.5 : 0.0)) return physics::Answer::Go;
        auto& s = static_cast<Shared&>(*shared);
        const Delivery delivery = deliveryOf(c);
        world.send(s.messages, frame.get(), c.other->owner, &delivery);
        world.send(messages, frame.get(), c.other->owner, &delivery);
        own.standAside(true);
        own.setSignal(s.number(), s.whenHit);
        world.after(s.seconds, {[](World&, Object* self, int) {
                                    auto& func = static_cast<TargetMessenger&>(*self);
                                    Pack* target = func.pack();
                                    if (!target || !target->body || !target->body->added) return;
                                    const auto& values = static_cast<const Shared&>(*func.shared);
                                    target->setSignal(values.number(), values.back);
                                    target->standAside(false);
                                },
                                this, 0});
        return physics::Answer::Stop;
    }
};

}  // namespace

RERUN_FUNC(dwTargetMessenger, Shared, TargetMessenger);

}  // namespace rerun::world
