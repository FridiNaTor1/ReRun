// JG2's sinking bridge (0xcc1c0): bends down as long as a car is on it, and swings back afterwards. In the later versions (PS2 0x306440, HD 0x137598)
// every contact presses its middle down, the more the heavier, the faster and the nearer to the middle, and the boards spring back by themselves.
#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float most = 0;                         // +34
    int32_t sensor = 0;                     // +38: below 1 all of it
    float sinks = 0, comesBack = 0;         // +3c, +40: seconds
    float swings = 0;                       // +44: a second
    void load(Fields& f) override {
        f("m1_maxSink", most), f("m1_sensorId", sensor), f("m1_sinkTime", sinks), f("m1_restoreTime", comesBack), f("m1_restoreFrequency", swings);
    }
};

struct SinkingBridge final : Func {
    using Func::Func;
    float faster = 0, back = 0;  // +14: in a step; +18: a part of the way back in a second
    bool loaded = false;         // +1c: since the last step
    float sunk = 0;              // +20
    float since = 0, from = 0;   // +24, +28: when and from where it began to come back
    f32 weight, lever;           // PS2 +14, +18: of this step's contacts, and times their places from -1 to 1 along the bridge
    void state(StateHash& h) const override {
        Func::state(h), h.add(faster), h.add(back), h.add(loaded), h.add(sunk), h.add(since), h.add(from);
        if (world.setup.rules.overdrive()) h.add(weight), h.add(lever);
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            loaded = false, sunk = since = 0;
            faster = static_cast<float>(static_cast<double>(data().most) / data().sinks * world.stepLength());
            back = static_cast<float>(1.0 / data().comesBack);
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (world.setup.rules.overdrive()) {
            const f32 along = physics::pointBack(frame->place(), c.point).x * f32(1.0 / world.space->softBodies().shape(*frame->body)->half.x);
            const f32 near = std::abs(along);
            if (near < 0.875) {
                const f32 press = (c.speed * 0.03125 + 1.0) * (1.0 - near) * physics::wholeBody(*c.other).bundledMass * 0.00012207031;
                weight += press, lever += along * press;
            }
            return physics::Answer::Go;
        }
        if (data().sensor > 0 && !funcs::isSensor(data().sensor, c)) return physics::Answer::Go;
        if (c.other->pack->owner->kind() == 6) loaded = true;
        Func::contact(c);
        return physics::Answer::Ignore;
    }

    void step() override {
        if (world.setup.rules.overdrive()) return press();
        if (physics::SoftBody* body = world.space->softBodies().bend(*frame->body)) {
            if (body->priority <= 2) body->priority = 2, body->setForce({0, 0});
            physics::SoftPoints points = body->rest({0, physics::SoftForm::Tube});
            points.at[3].z = points.at[3].z - static_cast<double>(sunk);
            body->setPoints(points);
        }
        if (loaded) {
            if (sunk < data().most) sunk = static_cast<float>(static_cast<double>(faster) + sunk);
            loaded = false, from = sunk, since = world.time();
        } else if (sunk != 0) {
            const double part = (static_cast<double>(world.time()) - since) * back;
            const double turn = static_cast<double>(data().swings) * data().comesBack * part * static_cast<double>(6.2831855f);
            sunk = static_cast<float>((1.0 - part) * physics::cosine(turn) * from);
            if (part >= 1) sunk = 0;
        }
    }

private:
    void press() {  // PS2 0x3062b0, HD 0x1377e0
        if (!(weight > 0)) return;
        physics::SoftBody& body = world.space->softBodies().force(*frame->body);
        if (body.priority < 3) body.priority = 2, body.setSpring(2, 0);
        std::vector<physics::V3> way(7);
        way[3] = {std::clamp(lever.value(), -2.0f, 2.0f), 0, -std::min(weight.value(), 2.0f)};
        body.push({{0, physics::SoftForm::Curved}, std::move(way)}, body.spring.way / (world.space->softBodies().time.rate - body.spring.speed));
        weight = lever = 0;
    }

    const Shared& data() const { return static_cast<const Shared&>(*shared); }
};

}  // namespace

RERUN_FUNC(jh_SinkingBridge, Shared, SinkingBridge);

}  // namespace rerun::world
