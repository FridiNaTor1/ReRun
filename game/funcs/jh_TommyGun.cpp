// The Tommy gun: as long as it is held it swings from side to side, shoots, spits out shells, flashes, shakes its driver's pad and leans the
// car. When it is empty it shrinks away.
#include <cmath>

#include "funcs/delayed_load.h"
#include "funcs/arm.h"
#include "funcs/chance.h"
#include "funcs/later_aim.h"
#include "funcs/pull.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct GunShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    float pickupDelay = 0;                         // +60
    int32_t startAmmo = 0;                         // +64
    float fireDelay = 0, fxDelay = 0;              // +68, +6c
    std::string shell;                             // +70
    V3 shellPlace;                                 // +78
    V3 shellSpeed, shellSpeedSpread;               // +84, +90
    V3 shellTurning, shellTurningSpread;           // +9c, +a8
    std::string bullet;                            // +b4
    V3 bulletPlace;                                // +bc
    std::string flash;                             // +c8
    V3 flashPlace;                                 // +d0
    world::Ref<world::Object> sound;               // +dc
    float bulletSpeed = 0, bulletSpeedSpread = 0;  // +e4, +e8
    float shrinkTime = 0;                          // +ec
    float sprayAngle = 0, sprayTime = 1;           // +f0, +f4
    V3 leftHand, rightHand;                        // +f8, +104
    float recoil = 0, recoilSpread = 0;            // +110, +114
    std::array<world::Scalar, 2> rumble{};         // +118
    float lean = 0;                                // +120
    world::MessageList started, stopped;           // +124, +12c

    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_pickupDelay", pickupDelay), f("m1_startAmmo", startAmmo);
        f("m1_fireDelay", fireDelay), f("m1_fxDelay", fxDelay);
        f("m1_shellCasingPid", shell), f("m1_shellSpitPosition", shellPlace);
        f("m1_shellSpitLinSpeed", shellSpeed), f("m1_shellSpitLinSpeedOffset", shellSpeedSpread);
        f("m1_shellSpitAngSpeed", shellTurning), f("m1_shellSpitAngSpeedOffset", shellTurningSpread);
        f("m1_bulletPid", bullet), f("m1_bulletSpawnPosition", bulletPlace);
        f("m1_flashPid", flash), f("m1_flashAttachPosition", flashPlace);
        f("m1_fireSound", sound);
        f("m1_bulletSpeed", bulletSpeed), f("m1_bulletSpeedOffset", bulletSpeedSpread);
        f("m1_shrinkTime", shrinkTime);
        f("m1_maxSprayAngle", sprayAngle), f("m1_sprayTurnTime", sprayTime);
        f("m1_leftHandAttachPos", leftHand), f("m1_rightHandAttachPos", rightHand);
        f("m1_recoilAngle", recoil), f("m1_recoilAngleOffset", recoilSpread);
        f("m1_fireRumble", rumble), f("m1_carBendFactor", lean);
        f("m1_startFireMessages", started), f("m1_stopFireMessages", stopped);
        if (world.setup.rules.overdrive()) {
            startAmmo = 128;  // HD 0x17f3cc, PS2 0x2ee1d0
            fireDelay = 0.1f;  // HD 0x18125c
            fxDelay = 1.0f / 12;
        }
    }
};

class TommyGun final : public DelayedLoadWeapon {
public:
    using DelayedLoadWeapon::DelayedLoadWeapon;  // ready +20, stock +3c

    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().startAmmo)}; }

    void packActive(bool active) override {
        away();
        DelayedLoadWeapon::packActive(active);
    }
    void linksChanged() override {
        away();
        Weapon::linksChanged();
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe2060
        if (message.kind == world::MessageKind::Spawned) {
            world.after(0, {[](world::World&, Object* self, int) { static_cast<TommyGun*>(self)->take(); }, this, 0});
        } else if (message.kind == world::MessageKind::SetSwitch) {
            const bool on = static_cast<const world::SetSwitch&>(message).value == 1;
            if (on && !firing_) start();
            if (!on && firing_) stop();
        } else if (message.kind == world::MessageKind::Damage) {
            if (!ready_) return;
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!broken_ && state >= 2 && state <= 4) {  // 0xe1920
                broken_ = true;
                if (firing_) stop(), firing_ = true;  // and goes on when the car is whole again
            } else if (broken_ && state == 0) {  // 0xe1940
                broken_ = false;
                if (firing_) start();
            }
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xe2340
        if (!ready_) return;
        const Shared& s = data();
        pitch_ = 0;
        holdIt();
        if (left_ <= 0 || broken_ || !(static_cast<double>(s.pickupDelay) + taken_ <= world.time())) return;
        const V3 from = physics::softPoint(*frame->body, s.bulletPlace);
        if (const world::Pack* at = target()) {  // 0xe1d40
            const world::Pack& car = *holder();
            const V3 way = world.setup.rules.overdrive()
                               ? shotAt(car, from, physics::speedAt(*car.root().body, from), *at, s.bulletSpeed).way
                               : aim(from, *at, s.bulletSpeed);
            pitch_ = physics::arcTangent(way.z, std::sqrt(way.y * way.y + way.x * way.x));
        }
        if (firing_) shoot();
        pack()->setSignal(2, f32(recoil_ + pitch_).value());
        recoil_ = 0;
    }

    void state(world::StateHash& h) const override {
        DelayedLoadWeapon::state(h);
        h.add(side_), h.add(ready_), h.add(firing_), h.add(broken_), h.add(taken_), h.add(began_), h.add(lastBullet_), h.add(lastFlash_);
        h.add(spray_), h.add(left_), h.add(flash_), h.add(pitch_), h.add(recoil_);
    }

private:
    using Shared = GunShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    void away() {  // 0xe1960
        if (pack()->active) return;
        if (firing_) stop();
        ready_ = false;
    }

    void take() {  // 0xe19f0
        if (packInactive) return;
        const Shared& s = data();
        taken_ = world.time();
        loadAmmo(s.startAmmo);
        ready_ = true;
        firing_ = broken_ = false;
        began_ = lastBullet_ = lastFlash_ = 0;
        spray_ = pitch_ = recoil_ = 0;
        const physics::Pose place{s.flashPlace, {}};
        const world::Ref<world::Pack> made = throwBatch(world, s.flash, physics::softPose(*frame->body, place), worldSpeed());
        flash_ = made.get();
        if (made) {
            made->attachLater(*frame, place);
            made->hidden = true;
        }
        growOut(s.shrinkTime);
        pack()->hidden = false;
    }

    void empty() {  // 0xe1740
        const float time = data().shrinkTime;
        shrink({0, 0, 0}, time);
        world.after(time, {[](world::World&, Object* self, int) {  // 0xe16e0
                               auto& gun = *static_cast<TommyGun*>(self);
                               if (!gun.packInactive) gun.pack()->detachLater(true);
                           },
                           this, 0});
    }

    void start() {  // 0xe1820
        if (left_ <= 0) return;
        began_ = world.time();
        side_ = aside(world.random) >= 0.0 ? 1 : -1;
        firing_ = true;
        world.send(lists().started, this, frame.get());
    }

    void stop() {  // 0xe18d0
        if (flash_) flash_->hidden = true;
        firing_ = false;
        pack()->setSignal(1, 0);
        world.send(lists().stopped, this, frame.get());
    }

    // 0xe2270: both hands of the driver on it
    void holdIt() {
        const Shared& s = data();
        const auto put = [&](uint8_t which, const V3& at) {
            auto* arm = dynamic_cast<Arm*>(pack()->inSlot(which));
            if (arm) arm->target = {point(frame->place(), at), arm->pack()->rootPack()->root().place().turn};
        };
        put(9, s.leftHand);
        put(10, s.rightHand);
    }

    void shoot() {
        const Shared& s = data();
        const float now = world.time();
        spray_ = physics::sine((static_cast<double>(now) - began_) / s.sprayTime * static_cast<double>(6.2831855f)) * side_ * s.sprayAngle;
        pack()->setSignal(1, spray_.value());
        lean();
        spitShell();
        world.shakePad(pack()->rootPack(), world.number(s.rumble[0]), world.number(s.rumble[1]), world.stepLength(), 7);
        if (static_cast<double>(s.fxDelay) + lastFlash_ <= now) flare();
        else if (flash_) flash_->hidden = true;
        const double nextShot = world.setup.rules.overdrive() ? s.fireDelay + lastBullet_ : static_cast<double>(s.fireDelay) + lastBullet_;
        if (nextShot <= now) bullet();
    }

    // The car's body goes to and fro with it
    void lean() {
        const world::Pack* on = pack()->holder();
        physics::SoftBody* body = on ? world.space->softBodies().bend(*on->root().body) : nullptr;
        if (!body) return;
        spring(*body, {1000.0, 0.1f});
        const f32 by = physics::sine(spray_) * data().lean;
        physics::SoftPoints push{{0, physics::SoftForm::Curved}, std::vector<V3>(7)};
        push.at[4] = {by, by, 0};
        push.at[5] = {-by, by, 0};
        push.at[6] = {0, by, 0};
        body->push(push, f32(body->spring.way / (world.space->softBodies().time.rate - body->spring.speed)));
    }

    void spitShell() {  // 0xe1da0
        const Shared& s = data();
        const physics::Pose place = physics::softPose(*frame->body, {s.shellPlace, {}});
        const V3 speed = aside(world.random, s.shellSpeed, s.shellSpeedSpread);
        const V3 turning = aside(world.random, s.shellTurning, s.shellTurningSpread);
        throwBatch(world, s.shell, place, {rotate(place.turn, speed), rotate(place.turn, turning)});
    }

    void flare() {  // 0xe21c0
        lastFlash_ = world.time();
        if (flash_ && flash_->active) {
            flash_->setSignal(1, f32(aside(world.random) * static_cast<double>(3.1415927f)).value());
            flash_->hidden = false;
        }
        if (const auto* sound = dynamic_cast<const world::Resource*>(data().sound.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
    }

    void bullet() {  // 0xe1b50
        const Shared& s = data();
        lastBullet_ = world.time();
        const f32 fast = world.random.next() * static_cast<double>(s.bulletSpeedSpread) * static_cast<double>(3.051851e-05f) + s.bulletSpeed;
        const physics::Pose place = physics::softPose(*frame->body, {s.bulletPlace, {}});
        recoil_ = aside(world.random) * s.recoilSpread + s.recoil;
        physics::Motion speed = worldSpeed();
        const V3 way = axisX(place.turn);
        speed.linear = {fast * way.x + speed.linear.x, fast * way.y + speed.linear.y, fast * way.z + speed.linear.z};
        speed.angular = {};
        const bool later = world.setup.rules.overdrive();
        const world::Ref<world::Pack> made = throwBatch(world, s.bullet, place, speed, !later);
        if (made) {
            world::Births::record(pack(), *made, s.bullet);
            made->sendSpawned(frame.get(), this);
            if (later) made->activateNow();  // PS2 0x2eea70 calls 0x195160: the bullet moves in the step it is fired
        }
        const world::Pack* on = pack()->holder();
        if (made && on) world.space->ignore(*on->body, *made->body, 1);
        if (--left_ >= 1) return;
        stop();
        empty();
    }

    int32_t side_ = 0;                    // +1c: to which one it swings first, 1 or -1
    bool firing_ = false;                 // +28
    bool broken_ = false;                 // +40: the car is
    float taken_ = 0, began_ = 0;         // +24, +2c
    float lastBullet_ = 0, lastFlash_ = 0;  // +30, +34
    f32 spray_;                           // +38
    world::Weak<world::Pack> flash_;      // +44
    f32 pitch_, recoil_;                  // +48, +4c
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_TommyGun, rerun::funcs::GunShared, rerun::funcs::TommyGun);
}
