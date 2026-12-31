// TR3's catapults (0xc7560): what drives onto the paddle hangs on it until it is up, and flies to a given place.
// Later versions (PS2 0x30ca30, 0x30c730, 0x30c450) only tell the paddle's joint where to go, four times too far while it fires, and let the load go
// with the paddle's own speed on top, its nose in the direction of flight.
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/throw.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    bool onlyCars = false, passes = false;          // +34, +35
    int32_t sensor = 0, signal = 0;                 // +38, +3c
    float ready = 0, fired = 0;                     // +40, +44: degrees
    float fires = 0, stays = 0, comesBack = 0;      // +48, +4c, +50: seconds
    float near = 0;                                 // +58
    V3 shake;                                       // +5c
    MessageList firing, up, back, down;             // +68 to +80
    bool reloads = true;                            // PS2 +36: comes back by itself, else with the switch message 3
    void load(Fields& f) override {
        float bend = 0;  // +54: nothing reads it
        f("m1_onlyCars", onlyCars), f("m1_cancelCollisions", passes), f("m1_launchSensorId", sensor), f("m1_launchDofSignalId", signal);
        f("m1_readyAngle", ready), f("m1_firedAngle", fired), f("m1_firingTime", fires), f("m1_stayFiredTime", stays), f("m1_readyingTime", comesBack);
        f("m1_bendFactor", bend), f("m1_thresholdDistance", near), f("m1_launchRumble", shake);
        if (f.has("m1_autoReload")) f("m1_autoReload", reloads);
        f("m1_startFiringMsgs", firing), f("m1_startFiredMsgs", up), f("m1_startReadyingMsgs", back), f("m1_startReadyMsgs", down);
    }
};

struct Catapult final : Func {
    using Func::Func;
    enum class Does : uint32_t { Waits = 1, Fires, Stays, ComesBack };
    V3 target;                             // +14
    float speed = 50;                      // +20: along the ground
    bool on = false;                       // +24
    Does does = Does::Waits;               // +28
    float from = 0, to = 0;                // +2c, +30
    float since = 0, seconds = 0;          // +34, +38
    Weak<Pack> load_;                      // +3c

    void load(Fields& f) override { f("m0_target", target), f("m0_horizontalLaunchSpeed", speed); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(static_cast<uint32_t>(does)), h.add(from), h.add(to), h.add(since), h.add(seconds), h.add(load_);
    }

    void packActive(bool active) override {
        on = active;
        if (active && !world.setup.rules.overdrive()) go(Does::Waits, data().ready, data().ready, -1);
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::SetSwitch && static_cast<const SetSwitch&>(message).value == 3 && world.setup.rules.overdrive()) {
            if (does == Does::Stays) comeBack();
            return;
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const Shared& s = data();
        if (!on || !funcs::isSensor(s.sensor, c)) return physics::Answer::Go;
        const physics::Answer answer = s.passes ? physics::Answer::Ignore : physics::Answer::Go;
        Pack& other = *c.other->pack->owner;
        if (does != Does::Waits || !other.active || (s.onlyCars && other.kind() != 6)) return answer;
        const V3 at = worldPoint(), there = other.root().place().position;
        const double x = static_cast<double>(there.x) - at.x, y = static_cast<double>(there.y) - at.y;
        const physics::f32 z = static_cast<double>(there.z) - at.z;
        if (std::sqrt(x * x + y * y + static_cast<double>(z) * z) > s.near) return answer;
        const physics::Pose own = frame->place(), place = other.root().place();  // 0xc70b0
        other.attachLater(*frame, {pointBack(own, place.position), physics::turnFromTo(own.turn, place.turn)});
        load_ = &other;
        go(Does::Fires, s.ready, s.fired, s.fires);
        send(static_cast<Shared&>(*shared).firing, frame.get());
        if (world.setup.rules.overdrive()) aim(static_cast<double>(s.fired) * kDegree * 4.0);
        const physics::Answer asked = Func::contact(c);
        return answer == physics::Answer::Go ? asked : answer;
    }

    void step() override {
        if (!on) return;
        auto& s = static_cast<Shared&>(*shared);
        if (world.setup.rules.overdrive()) return stepLater(s);
        const float part = seconds < 0 ? 0.0f : seconds == 0 ? 1.0f : static_cast<float>((static_cast<double>(world.time()) - since) / seconds);
        const float held = part < 1 ? part > 0 ? part : 0.0f : 1.0f;
        pack()->setSignal(s.signal >= 0 && s.signal <= 3 ? s.signal + 1 : 0,
                          static_cast<float>(((static_cast<double>(to) - from) * held + from) * static_cast<double>(0.017453292f)));
        if (part < 1) return;
        switch (does) {
            case Does::Waits: break;
            case Does::Fires:
                go(Does::Stays, s.fired, s.fired, s.stays);
                letGo();
                send(s.up, frame.get());
                break;
            case Does::Stays:
                go(Does::ComesBack, s.fired, s.ready, s.comesBack);
                send(s.back, frame.get());
                break;
            case Does::ComesBack:
                go(Does::Waits, s.ready, s.ready, -1);
                send(s.down, frame.get());
                break;
        }
    }

private:
    static constexpr float kDegree = 0.017453292f;

    void aim(double angle) {
        const int signal = data().signal;
        pack()->setSignal(signal >= 0 && signal <= 3 ? signal + 1 : 0, static_cast<float>(angle));
    }
    void comeBack() {
        auto& s = static_cast<Shared&>(*shared);
        go(Does::ComesBack, 0, 0, s.comesBack);
        aim(static_cast<double>(s.ready) * kDegree);
        send(s.back, frame.get());
    }
    void stepLater(Shared& s) {  // PS2 0x30c730
        if (does == Does::Waits || static_cast<float>(static_cast<double>(since) + seconds) > world.time()) return;
        switch (does) {
            case Does::Waits: break;
            case Does::Fires:
                go(Does::Stays, 0, 0, s.stays);
                aim(static_cast<double>(s.fired) * kDegree);
                hurl();
                send(s.up, frame.get());
                break;
            case Does::Stays:
                if (s.reloads) comeBack();
                break;
            case Does::ComesBack:
                go(Does::Waits, 0, 0, -1);
                send(s.down, frame.get());
                break;
        }
    }

    // PS2 0x30c450 and 0x1ce410
    struct Hurled final : Object {
        using Object::Object;
        Weak<Pack> what, mount;
        physics::Motion motion;
        void state(StateHash& h) const override { h.add(what), h.add(mount), h.add(motion.linear), h.add(motion.angular); }
    };
    void hurl() {
        const Ref<Pack> it = load_.get();
        load_ = {};
        if (packInactive || !it || !it->active) return;
        const Ref<Hurled> hurled = new Hurled(world);
        fly(*it, hurled->motion);
        if (it->isRoot()) return;
        hurled->what = it.get(), hurled->mount = it->holder();
        it->detach(false);
        world.later({[](World& game, Object* object, int) {  // 0x1ce260
            const auto& h = static_cast<const Hurled&>(*object);
            const Ref<Pack> what = h.what.get(), under = h.mount.get();
            if (!what || !under || !what->active || !under->active) return;
            const physics::Motion carried = under->root().speed();
            const physics::Motion all{carried.linear + h.motion.linear, carried.angular + h.motion.angular};
            what->setSpeed(all);
            physics::Pose place = what->root().place();
            place.turn = physics::bringXY(all.linear, physics::axisZ(place.turn));
            what->setPlace(place);
            game.space->ignore(*what->body, *under->body, 0.5);
        }, hurled, 0});
    }

    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void go(Does what, float here, float there, float time) { does = what, from = here, to = there, since = world.time(), seconds = time; }

    void letGo() {  // 0xc73f0
        if (load_ && load_->active) {
            load_->detachLater(false);
            world.space->ignore(*pack()->body, *load_->body, 1);
            world.after(0.1f, {[](World&, Object* self, int) { static_cast<Catapult*>(self)->shoot(); }, this, 0});
        } else {
            load_ = {};
        }
    }

    void shoot() {  // 0xc72a0
        if (packInactive) return;
        const Ref<Pack> it = load_.get();
        load_ = {};
        if (!it || !it->active) return;
        physics::Motion motion;
        const float time = fly(*it, motion);
        physics::pushToSpeed(*it->root().body, motion, 7);
        world.space->ignore(*pack()->body, *it->body, time);
    }
    float fly(Pack& it, physics::Motion& motion) {
        const float time = funcs::throwTo(world, it, target, speed, &motion);
        // It turns over once on its way, half a turn to a side or the other
        V3 over = physics::cross(motion.linear, {0, 0, 1});
        physics::normalize(over);
        constexpr double kOnce = 6.2831854820251465;
        over = {over.x * (-2 * kOnce), over.y * (-2 * kOnce), world.stepCount() & 1 ? kOnce : -kOnce};
        const double part = 1.0 / static_cast<double>(time);
        motion.angular = {over.x * part, over.y * part, over.z * part};
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(it))
            its->takeOver(time, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer | Control::kEndsOnGround);
        const V3& shake = data().shake;
        world.shakePad(&it, shake.x, shake.y, shake.z, 4);
        return time;
    }
};

}  // namespace

RERUN_FUNC(jh_Catapult, Shared, Catapult);

}  // namespace rerun::world
