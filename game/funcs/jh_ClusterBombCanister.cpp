// The canister of cluster bombs: its door opens, all bombs come out one after the other, it falls off and is gone
#include <algorithm>

#include "funcs/chance.h"
#include "funcs/delayed_load.h"
#include "funcs/explosion.h"
#include "funcs/throw.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::V3;

struct CanisterShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string bomb;                             // +60
    int32_t bombs = 0;                            // +68
    float launchTime = 0;                         // +6c: for all of them
    V3 from, fromSpread;                          // +70, +7c
    V3 speed, turning, speedSpread, turningSpread;  // +88, +94, +a0, +ac
    int32_t doorSignal = 0;                       // +b8
    float doorTime = 0, closed = 0, open = 0;     // +bc, +c0, +c4: degrees
    float sizeTime = 0, waits = 0, falls = 0;     // +c8, +cc, +d0
    float hard = 0;                               // +d4
    world::MessageList opening, bounces;          // +d8, +e0
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_clusterBombPid", bomb), f("m1_clusterBombCount", bombs), f("m1_launchTime", launchTime);
        if (world.setup.rules.overdrive()) bombs = 5;
        f("m1_launchLc", from), f("m1_launchLcOffset", fromSpread), f("m1_launchLinSpeed", speed), f("m1_launchAngSpeed", turning);
        f("m1_launchLinSpeedOffset", speedSpread), f("m1_launchAngSpeedOffset", turningSpread);
        f("m1_doorOpenSignalId", doorSignal), f("m1_doorOpenTime", doorTime), f("m1_doorClosedAngle", closed), f("m1_doorOpenAngle", open);
        f("m1_sizeTime", sizeTime), f("m1_waitingTime", waits), f("m1_detachedTime", falls), f("m1_bounceThreshold", hard);
        f("m1_startOpeningMsgs", opening), f("m1_bounceMsgs", bounces);
    }
};

class Canister final : public DelayedLoadWeapon {
public:
    using DelayedLoadWeapon::DelayedLoadWeapon;  // ready +1c, stock +20

    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().bombs)}; }
    int killLine() override { return 0xe6; }

    void packActive(bool active) override {  // 0xe9990
        // When it leaves together with its car the original would drop all bombs at once, but each looks whether the pack is still there: none falls
        if (active) world.after(0.1f, {&call<&Canister::take>, this, 0});
        else end();
        DelayedLoadWeapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe9360
        if (message.kind == world::MessageKind::SetSwitch) {
            if (!ready_) return;
            if (static_cast<const world::SetSwitch&>(message).value == 1 && phase_ == Ready) {  // 0xe9310
                go(Opening, data().closed, data().open, data().doorTime);
                world.send(lists().opening, this, frame.get(), nullptr);
            }
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (ready_ && pack()->rootPack() == pack() && data().hard < c.speed) world.send(lists().bounces, this, frame.get(), nullptr);
        return physics::Answer::Go;
    }

    void step() override {  // 0xe9a30
        if (!ready_) return;
        const Shared& s = data();
        const double gone = lasts_ < 0 ? 0.0 : lasts_ == 0 ? 1.0 : (static_cast<double>(world.time()) - since_) / lasts_;
        if (phase_ == Opening) {
            const double part = std::clamp(physics::f32(gone).value(), 0.0f, 1.0f);
            const physics::f32 angle = ((static_cast<double>(to_) - from_) * part + from_) * static_cast<double>(0.017453292f);
            if (s.doorSignal >= 0 && s.doorSignal <= 3) pack()->setSignal(s.doorSignal + 1, angle.value());
        }
        if (!((phase_ == Opening ? static_cast<double>(physics::f32(gone)) : gone) >= 1)) return;
        switch (phase_) {
            case Coming: return go(Ready, s.closed, s.closed, -1);  // 0xe9230
            case Ready: return;
            case Opening:  // 0xe96d0
                go(Launching, s.open, s.open, s.launchTime);
                for (int32_t i = 0; i < left_; i++)
                    world.after(physics::f32(static_cast<double>(s.launchTime) * i / left_).value(), {&call<&Canister::launch>, this, 0});
                return;
            case Launching: return go(Waiting, s.open, s.open, s.waits);  // 0xe9260
            case Waiting:
                go(Falling, s.open, s.open, s.falls);
                pack()->detachLater(false);
                world.after(world.stepLength(), {&call<&Canister::jump>, this, 0});
                world.space->ignore(*pack()->body, *pack()->rootPack()->body, 0.25);
                return;
            case Falling:
                end();
                return;
        }
    }

    void state(world::StateHash& h) const override {
        DelayedLoadWeapon::state(h);
        h.add(ready_), h.add(left_), h.add(on_), h.add(static_cast<uint32_t>(phase_)), h.add(since_), h.add(lasts_), h.add(from_), h.add(to_);
    }

private:
    using Shared = CanisterShared;
    enum Phase : uint8_t { Coming = 1, Ready, Opening, Launching, Waiting, Falling };
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    template <void (Canister::*what)()>
    static void call(world::World&, world::Object* self, int) {
        (static_cast<Canister*>(self)->*what)();
    }

    void go(Phase phase, float from, float to, float seconds) { phase_ = phase, from_ = from, to_ = to, lasts_ = seconds, since_ = world.time(); }

    void take() {  // 0xe9460
        if (packInactive) return;
        ready_ = true;
        loadAmmo(data().bombs);
        on_ = pack()->holder();
        go(Coming, data().closed, data().closed, data().sizeTime);  // 0xe9140
        growOut(data().sizeTime);
        pack()->hidden = false;
    }

    void end() {  // 0xe97c0
        world.forget(this, &call<&Canister::take>), world.forget(this, &call<&Canister::launch>);
        if (!ready_) return;
        ready_ = false;
        if (!packInactive) pack()->setDamage(5);
        on_ = nullptr;
    }

    void launch() {  // 0xe94b0
        if (packInactive) return;
        const Shared& s = data();
        physics::Pose place = worldPlace();
        physics::Motion speed = worldSpeed();
        const bool later = world.setup.rules.overdrive();
        if (later) {  // PS2 0x2dd0c0
            const float side = static_cast<float>(aside(world.random) * s.fromSpread.y);
            place.position += rotate(place.turn, s.from + V3{0, side, 0});
            speed.linear += rotate(place.turn, s.speed + V3{0, 2 * side, 0});
        } else {
            place.position += rotate(place.turn, s.from + spread(s.fromSpread));
            speed.linear += rotate(place.turn, s.speed + spread(s.speedSpread));
        }
        speed.angular += rotate(place.turn, s.turning + spread(s.turningSpread));
        const world::Ref<world::Pack> made = throwBatch(world, s.bomb, place, speed, !later);
        left_--;
        if (!made) return;
        world::Births::record(pack(), *made, s.bomb);
        made->sendSpawned(frame.get(), this);
        if (later) made->activateNow();  // PS2 0x195160, before the step ends
        if (auto* exploder = dynamic_cast<Exploder*>(made->find("jh_Exploder", false))) exploder->by = on_.get(), exploder->weapon = this;
        if (on_) world.space->ignore(*on_->body, *made->body, later ? 0.5f : 2);
    }
    V3 spread(const V3& by) {  // 0xbd040
        const double x = aside(world.random) * by.x, y = aside(world.random) * by.y, z = aside(world.random) * by.z;
        return {x, y, z};
    }

    void jump() {  // 0xe9820: off the car, along its z
        if (!frame || !frame->body) return;
        const V3 up = axisZ(worldPlace().turn);
        throwWith(*pack(), {{up.x * 10.0, up.y * 10.0, up.z * 10.0}, worldSpeed().angular}, 5);
    }

    world::Weak<world::Pack> on_;   // +24: the car
    Phase phase_ = Coming;          // +28
    float since_ = 0, lasts_ = 0;   // +2c, +30: below 0 it does not end by itself
    float from_ = 0, to_ = 0;       // +34, +38
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_ClusterBombCanister, rerun::funcs::CanisterShared, rerun::funcs::Canister);
}
