// Sends its messages with every contact of its shapes.
#include "funcs/arena.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = -1;        // +34
    bool onlyCars = false;      // +38
    bool passThrough = false;   // +39
    MessageList messages;       // +3c
    void load(Fields& f) override {
        f("m1_sensorId", sensor);
        f("m1_onlyVehicles", onlyCars);
        f("m1_cancelCollisions", passThrough);
        f("m1_contactMsgs", messages);
    }
};

struct SimpleSensor final : Func {
    using Func::Func;
    MessageList messages;  // +14
    void load(Fields& f) override { f("m0_contactMsgs", messages); }

    physics::Answer contact(const physics::Contact& c) override {  // 0xf6050
        auto& s = static_cast<Shared&>(*shared);
        if (!funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        const Pack& other = *c.other->pack->owner;
        if (!s.onlyCars || other.kind() == 6) {
            const Delivery delivery = deliveryOf(c);
            Frame* from = &other.root();
            world.send(s.messages, this, from, &delivery);
            world.send(messages, this, from, &delivery);
        }
        return s.passThrough ? physics::Answer::Ignore : physics::Answer::Go;
    }
};

}  // namespace

RERUN_FUNC(jh_SimpleSensor, Shared, SimpleSensor);

}  // namespace rerun::world
