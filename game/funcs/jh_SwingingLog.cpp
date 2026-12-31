// JG1's swinging logs (0xce2f0): a signal of the pack swings between two angles for ever, and a car that is hit from the front flies away.
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/match_parts.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t score = 0, sensor = 0, signal = 0;  // +34, +38, +3c
    float up = 0, faster = 0;                   // +40, +44
    MessageList hits, swings;                   // +48, +50
    void load(Fields& f) override {
        f("m1_hitScoreId", score), f("m1_hitSensorId", sensor), f("m1_swingSignalId", signal), f("m1_popupThrust", up), f("m1_gsvHitScale", faster);
        f("m1_hitMsgs", hits), f("m1_swingMsgs", swings);
    }
};

struct SwingingLog final : Func {
    using Func::Func;
    float first = 0.785398185f, last = -0.785398185f, seconds = 3, says = 0;  // +14, +18, +1c, +20: at that angle on either side, on its way in
    bool swinging = false;                                                    // +24
    float began = 0, often = 0, wide = 0;                                     // +28, +2c, +30

    void load(Fields& f) override { f("m0_startAngle", first), f("m0_endAngle", last), f("m0_swingTime", seconds), f("m0_swingMsgDispatchAngle", says); }
    void state(StateHash& h) const override { Func::state(h), h.add(swinging), h.add(began), h.add(often), h.add(wide); }

    void packActive(bool active) override {
        swinging = active;
        if (!active) return;
        began = world.time(), wide = static_cast<float>(static_cast<double>(last) - first), often = static_cast<float>(1.0 / seconds);
    }

    physics::Answer contact(const physics::Contact& c) override {
        auto& s = static_cast<Shared&>(*shared);
        if (!funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        Pack& hit = *c.other->pack->owner->rootPack();
        if (hit.kind() != 6) return physics::Answer::Ignore;
        const bool later = world.setup.rules.overdrive();  // PS2 0x304e00 throws the car and nothing else
        if (auto* flags = later ? nullptr : dynamic_cast<FlagCarrier*>(hit.find("rh_flagHandler", false))) flags->loseFlag(nullptr, true);
        physics::Motion speed = worldSpeed();
        const V3 at = worldPoint(), there = hit.root().place().position;
        const V3& v = speed.linear;
        if (v.x * (static_cast<double>(there.x) - at.x) + v.z * (static_cast<double>(there.z) - at.z) + v.y * (static_cast<double>(there.y) - at.y) < 0) return physics::Answer::Ignore;
        const double faster = s.faster;
        speed.linear = {v.x * faster, v.y * faster, std::fabs(static_cast<double>(v.z)) * faster + s.up};
        physics::jointOf(*hit.root().body).steer(&speed.linear.x, 5);
        using Control = physics::CarControl;
        if (funcs::Car* car = later ? nullptr : funcs::carOf(hit))
            car->takeOver(1, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer | Control::kEndsOnGround);
        world.space->ignore(*pack()->rootPack()->body, *hit.body, 1);
        if (!later) {
            hit.setDamage(1, nullptr, nullptr, funcs::points(s.score));
            hit.setDamage(0);
        }
        world.send(s.hits, this, &hit.root());
        Func::contact(c);
        return physics::Answer::Ignore;
    }

    void step() override {
        if (!swinging) return;
        auto& s = static_cast<Shared&>(*shared);
        const double turn = ((static_cast<double>(world.time()) - began) * often + 0.5) * static_cast<double>(6.2831855f);
        const auto angle = static_cast<float>((physics::cosine(turn) + 1.0) * wide * 0.5 + first);
        const int signal = s.signal >= 0 && s.signal <= 3 ? s.signal + 1 : 0;
        const float before = signal ? pack()->signals[static_cast<size_t>(signal - 1)] : 0;
        if ((before < -says && -says <= angle) || (says < before && angle <= says)) send(s.swings, frame.get());
        pack()->setSignal(signal, angle);
    }
};

}  // namespace

RERUN_FUNC(jh_SwingingLog, Shared, SwingingLog);

}  // namespace rerun::world
