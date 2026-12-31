// A cannon of the broadside: its door opens, it slides out, and in and shut again after the last shot
#include "funcs/broadside_cannon.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

constexpr float kDegree = 0.017453292f;

struct BroadsideCannonShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t slideSignal = 0, doorSignal = 0;      // +34, +38
    std::string shell;                            // +3c
    float speed = 0;                              // +44: of the shell
    float sizeTime = 0;                           // +48
    float doorOpen = 0, doorShut = 0, doorTime = 0;  // +4c, +50: degrees; +54
    float in = 0, out = 0, slideTime = 0;         // +58, +5c, +60
    world::MessageList whenFired;                 // +64
    void load(world::Fields& f) override {
        f("m1_cannonSlideSignalId", slideSignal), f("m1_doorRotateSignalId", doorSignal), f("m1_cannonShellPid", shell), f("m1_fireSpeed", speed), f("m1_sizeTime", sizeTime);
        f("m1_doorOpenAngle", doorOpen), f("m1_doorClosedAngle", doorShut), f("m1_doorTime", doorTime);
        f("m1_cannonInPosition", in), f("m1_cannonOutPosition", out), f("m1_cannonSlideTime", slideTime), f("m1_fireMsgs", whenFired);
    }
};

class Cannon final : public BroadsideCannon {
public:
    using BroadsideCannon::BroadsideCannon;

    double seconds() const override { return static_cast<double>(data().slideTime) + data().doorTime + data().sizeTime; }

    void packActive(bool active) override {
        if (active) {  // 0xeb2d0
            const BroadsideCannonShared& s = data();
            ready_ = true;
            phase_ = Shut;
            signal(s.doorSignal, static_cast<double>(s.doorShut) * kDegree);
            signal(s.slideSignal, s.in);
            growOut(*pack(), s.sizeTime);
            pack()->hidden = false;
            world.after(s.sizeTime, {&open, this, 0});
        } else {  // 0xeb480
            ready_ = false;
            world.forget(this, &open), world.forget(this, &gone);
        }
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xeb950
        if (message.kind == world::MessageKind::Spawned) weapon_ = dynamic_cast<Weapon*>(delivery.sender);
        Func::receive(message, delivery);
    }

    void step() override {  // 0xeb570
        if (!ready_ || phase_ == Shut || phase_ == Out) return;
        const float door = door_.part(world.time()), slide = slide_.part(world.time());
        signal(data().doorSignal, door_.at(door));
        signal(data().slideSignal, slide_.at(slide));
        if (door < 1 || slide < 1) return;
        if (phase_ == Closing) {
            phase_ = Shut;
            shrink(*pack(), {0, 0, 0}, data().sizeTime);  // 0xeb4a0
            world.after(data().sizeTime, {&gone, this, 0});
        } else {
            phase_ = Out;
        }
    }

    void fire() override {
        if (phase_ != Out) return;
        const BroadsideCannonShared& s = data();
        const physics::Pose at = worldPlace();
        const bool later = world.setup.rules.overdrive();
        const auto shell = throwBatch(world, s.shell, at, {physics::axisX(at.turn) * static_cast<double>(s.speed), {}}, !later);
        if (shell) {
            world::Births::record(pack(), *shell, s.shell);
            shell->sendSpawned(frame.get(), weapon_.get());
            if (later) shell->activateNow();  // PS2 0x2d9f10, before the two-second collision exclusion
            if (const world::Pack* on = pack()->holder()) world.space->ignore(*shell->body, *on->body, 2);
        }
        world.send(static_cast<BroadsideCannonShared&>(*shared).whenFired, this, frame.get());
    }

    void close() override {
        if (phase_ != Out) return;
        const BroadsideCannonShared& s = data();
        slide_ = {s.out, s.in, world.time(), s.slideTime};
        door_ = {f32(static_cast<double>(s.doorOpen) * kDegree).value(), f32(static_cast<double>(s.doorShut) * kDegree).value(), static_cast<float>(static_cast<double>(world.time()) + s.slideTime), s.doorTime};
        phase_ = Closing;
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(static_cast<uint32_t>(phase_)), h.add(ready_), h.add(weapon_);
        for (const Way& w : {door_, slide_}) h.add(w.from), h.add(w.to), h.add(w.since), h.add(w.seconds);
    }

private:
    const BroadsideCannonShared& data() const { return static_cast<const BroadsideCannonShared&>(*shared); }

    struct Way {
        float from = 0, to = 0, since = 0, seconds = 0;
        float part(float time) const {
            const f32 now = (static_cast<double>(time) - since) / seconds;
            return now < 1 ? now > 0 ? now.value() : 0 : 1;
        }
        double at(float part) const { return (static_cast<double>(to) - from) * part + from; }
    };

    void signal(int32_t to, double value) const { pack()->setSignal(to >= 0 && to <= 3 ? to + 1 : 0, static_cast<float>(value)); }

    static void open(world::World& world, Object* object, int) {  // 0xeb1d0
        auto* self = static_cast<Cannon*>(object);
        if (self->packInactive || self->phase_ != Shut) return;
        const BroadsideCannonShared& s = self->data();
        self->door_ = {f32(static_cast<double>(s.doorShut) * kDegree).value(), f32(static_cast<double>(s.doorOpen) * kDegree).value(), world.time(), s.doorTime};
        self->slide_ = {s.in, s.out, static_cast<float>(static_cast<double>(world.time()) + s.doorTime), s.slideTime};
        self->phase_ = Opening;
    }
    static void gone(world::World&, Object* object, int) {  // 0xeb230
        if (auto* self = static_cast<Cannon*>(object); !self->packInactive) self->pack()->detachLater(true);
    }

    world::Weak<Weapon> weapon_;  // +14
    bool ready_ = false;          // +18
    enum Phase : uint32_t { Shut, Out, Closing, Opening } phase_ = Shut;  // +1c
    Way door_, slide_;            // +20, +30
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_BroadsideCannon, rerun::funcs::BroadsideCannonShared, rerun::funcs::Cannon);
}
