// The chain gun: turns to its target by itself, its barrels start to turn when the trigger is pulled and once they are fast enough it fires
#include <algorithm>
#include <array>
#include <cmath>

#include "funcs/chance.h"
#include "funcs/delayed_load.h"
#include "funcs/later_aim.h"
#include "funcs/pull.h"
#include "funcs/steer.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct GatlingShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    int32_t startAmmo = 0;                         // +60
    world::Ref<world::Object> sound;               // +64
    float fireDelay = 0, pickupDelay = 0;          // +6c, +70
    float shrinkTime = 0;                          // +74
    float spinUpTime = 0, spinMost = 0;            // +78, +7c
    float turnRate = 0;                            // +80
    bool level = false;                            // +84: without a target it lies as the car, else upright
    std::string bullet;                            // +88
    V3 bulletPlace;                                // +90
    float bulletSpeed = 0, bulletSpeedSpread = 0;  // +9c, +a0
    std::string shell;                             // +a4
    V3 shellPlace;                                 // +ac
    V3 shellSpeed, shellSpeedSpread;               // +b8, +c4
    V3 shellTurning, shellTurningSpread;           // +d0, +dc
    std::string flash;                             // +e8
    V3 flashPlace;                                 // +f0
    int32_t flashSignal = 0, plumeSignal = 0;      // +fc, +100
    std::array<world::Scalar, 2> rumble{};         // +104
    bool chooses = false;                          // +10c: anew in every step
    bool anyWay = false;                           // +10d: also turns to what is not in front of it
    bool chooseWithout = false;                    // +10e: when it has no target
    world::MessageList started, stopped;           // +110, +118

    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_startAmmo", startAmmo), f("m1_fireSound", sound);
        f("m1_fireDelay", fireDelay), f("m1_pickupDelay", pickupDelay), f("m1_shrinkTime", shrinkTime);
        f("m1_spinUpTime", spinUpTime), f("m1_maxSpinRate", spinMost);
        f("m1_orientSpeed", turnRate), f("m1_orientLocal", level);
        f("m1_bulletPid", bullet), f("m1_bulletSpawnPosition", bulletPlace);
        f("m1_bulletSpeed", bulletSpeed), f("m1_bulletSpeedOffset", bulletSpeedSpread);
        f("m1_shellCasingPid", shell), f("m1_shellSpitPosition", shellPlace);
        f("m1_shellSpitLinSpeed", shellSpeed), f("m1_shellSpitLinSpeedOffset", shellSpeedSpread);
        f("m1_shellSpitAngSpeed", shellTurning), f("m1_shellSpitAngSpeedOffset", shellTurningSpread);
        f("m1_flashPid", flash), f("m1_flashAttachPosition", flashPlace);
        f("m1_flashBaseRotateSignalId", flashSignal), f("m1_flashPlumeRotateSignalId", plumeSignal);
        f("m1_fireRumble", rumble);
        f("m1_dynamicTargetSelection", chooses), f("m1_trackTargetOutOfCone", anyWay), f("m1_staticAutoTarget", chooseWithout);
        f("m1_startFiringMsgs", started), f("m1_stopFiringMsgs", stopped);
        if (world.setup.rules.overdrive()) {
            startAmmo = 96;  // HD 0x16b248, PS2 0x2e1470
            fireDelay = 0.09f;  // 0x16c9a0–0x16c9cc even for the gunship
            if (name == 17) {
                farthest = spinUpTime == 0 ? 96 : 150;  // left and right gunship mounts
            } else {
                nearest = 0, farthest = 64;
                aside = above = 0x1.ddb3d6p+1f, tolerance = 0x1.bdb3d4p+3f;
            }
        }
    }
};

// When a bullet of that speed, shot now, is as far away as what lies at `way`; `theirs`, `own`: how that and the gun move
f32 leadTime(const V3& way, const V3& theirs, const V3& own, float speed) {
    const double x = theirs.x - own.x, y = theirs.y - own.y, z = theirs.z - own.z;
    const f32 perSpeed = 1.0 / (static_cast<double>(speed) * speed);
    const f32 a = (x * x + y * y + z * z) * perSpeed - 1.0;
    if (!(a < 0)) return 0;
    const double half = (z * way.z + y * way.y + x * way.x) * perSpeed, b = half + half;
    return (-b - std::sqrt(b * b - (way.x * way.x + way.y * way.y + way.z * way.z) * perSpeed * a * 4.0)) / (a + a);
}

class GatlingGun final : public DelayedLoadWeapon {
public:
    using DelayedLoadWeapon::DelayedLoadWeapon;  // ready +34, stock +40

    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().startAmmo)}; }  // 0xe6990

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe7660
        if (message.kind == world::MessageKind::Spawned) {
            world.after(world.stepLength(), {[](world::World&, Object* self, int) { static_cast<GatlingGun*>(self)->take(); }, this, 0});
        } else if (message.kind == world::MessageKind::SetSwitch) {
            if (!ready_) return;
            const int value = static_cast<const world::SetSwitch&>(message).value;
            if (value == 1 && !firing_) start();
            if (value == 0 && firing_) stop();
        } else if (message.kind == world::MessageKind::Damage) {
            if (!ready_) return;
            const int state = static_cast<const world::Damage&>(message).newState;
            if (state == 0) {
                stuck_ = broken_ = false;
            } else if (!broken_ && !stuck_ && state >= 2 && state <= 4) {
                hideFlash();
                (state == 4 ? broken_ : stuck_) = true;
            }
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xe7920
        if (!ready_ || broken_) return;
        const Shared& s = data();
        if (s.aims) {
            if (world.setup.rules.overdrive()) {
                train();
                if (stuck_) return;
            } else {
                if (stuck_) return ahead();
                follow();
            }
        }
        if (!firing_ || left_ <= 0 || !(static_cast<double>(s.pickupDelay) + taken_ <= world.time())) return;
        world.shakePad(pack()->rootPack(), world.number(s.rumble[0]), world.number(s.rumble[1]), world.stepLength(), 7);
        spin_ = std::clamp(static_cast<double>(spin_) + faster_, 0.0, static_cast<double>(s.spinMost));
        barrels().steer(&spin_, 5);
        if (!(static_cast<double>(s.spinMost) - faster_ <= spin_)) return;
        spitShell();
        const double nextShot = world.setup.rules.overdrive() ? s.fireDelay + lastBullet_ : static_cast<double>(s.fireDelay) + lastBullet_;
        if (nextShot <= world.time()) return bullet();
        if ((world.ticks() & 7) == 0) hideFlash();
    }

    void state(world::StateHash& h) const override {
        DelayedLoadWeapon::state(h);
        h.add(flash_), h.add(at_), h.add(spin_), h.add(faster_), h.add(lastBullet_), h.add(ready_), h.add(taken_), h.add(firing_), h.add(left_);
        h.add(broken_), h.add(stuck_);
    }

private:
    using Shared = GatlingShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    physics::MovingJoint& barrels() const { return physics::jointOf(*frame->body->children.front()); }

    void hideFlash() {
        if (flash_) flash_->hidden = true;
    }

    void take() {  // 0xe6cd0
        if (packInactive) return;
        const Shared& s = data();
        taken_ = world.time();
        loadAmmo(s.startAmmo);
        ready_ = true;
        spin_ = 0;
        firing_ = stuck_ = broken_ = false;
        const physics::Pose place{s.flashPlace, {}};
        const world::Ref<world::Pack> made = throwBatch(world, s.flash, physics::softPose(*frame->body, place), worldSpeed());
        flash_ = made.get();
        if (made) {
            made->attachLater(*frame, place);
            made->hidden = true;
        }
        growOut(s.shrinkTime);
        pack()->hidden = false;
        lastBullet_ = 0;
    }

    void empty() {  // 0xe72b0
        ready_ = firing_ = false;
        hideFlash();
        shrink({0.02f, 0.02f, 0.02f}, data().shrinkTime);
        world.after(data().shrinkTime, {[](world::World&, Object* self, int) {  // 0xe6ed0
                                            auto& gun = *static_cast<GatlingGun*>(self);
                                            if (!gun.packInactive) gun.pack()->detachLater(true);
                                        },
                                        this, 0});
    }

    void start() {  // 0xe7390
        const Shared& s = data();
        spin_ = barrels().speeds()[0];
        if (s.aims && !s.chooses) at_ = target();
        faster_ = s.spinUpTime <= 0 ? f32(s.spinMost) : f32(static_cast<double>(s.spinMost) / s.spinUpTime * world.stepLength());
        firing_ = true;
        world.send(lists().started, this, frame.get());
    }

    void stop() {  // 0xe6f10
        at_ = nullptr;
        hideFlash();
        firing_ = false;
        world.send(lists().stopped, this, frame.get());
    }

    // PS2 0x2e1870, 0x2e2260, 0x2e2340. The gunship chooses one target for both cannons.
    Weapon* carrier() const {
        if (data().name != 17) return nullptr;
        const world::Pack* on = pack()->holder();
        return on ? dynamic_cast<Weapon*>(on->find("jh_Helicopter")) : nullptr;
    }

    void train() {
        auto& joint = physics::jointOf(*frame->body);
        if (joint.ways() != 2 || !joint.angles()) return;
        const Weapon* ship = carrier();
        const world::Pack* at = stuck_ ? nullptr : (ship ? ship : this)->target();
        f32 angles[2]{};
        if (at) {
            const world::Pack& car = *holder();
            const V3 from = frame->place().position;
            const V3 own = physics::speedAt(*car.root().body, from);
            const V3 way = rotateBack(pack()->root().place().turn, shotAt(car, from, own, *at, data().bulletSpeed).way);
            angles[0] = std::clamp(physics::arcTangent(way.y, way.x), -0.5, 0.5);
            angles[1] = std::clamp(-physics::arcTangent(way.z, std::sqrt(way.x * way.x + way.y * way.y)), -0.5, 0.5);
        }
        const auto gains = physics::springGains(at ? 8 : 1, at ? 1 : 0.75, {physics::kStepSeconds, physics::kStepRate});
        f32 push[2];
        for (int i = 0; i < 2; ++i)
            push[i] = (angles[i] - joint.angles()[i]) * gains.way - joint.speeds()[i] * gains.speed;
        joint.push(push, 2);
    }

    // To its target, or ahead when it has none
    void follow() {
        const Shared& s = data();
        const auto there = [&] { return at_ && at_->active; };  // 0x8b670
        if (s.chooses || (s.chooseWithout && !there())) at_ = target();
        if (!there()) {
            at_ = nullptr;
            return ahead();
        }
        if (!s.anyWay) {
            const V3 way = pointBack(worldPlace(), at_->middle());
            const f32 side = way.y * s.aside, up = way.z * s.above;
            if (way.x * way.x + s.tolerance < side * side + up * up) return ahead();
        }
        // 0xe6a80: where it will be when a bullet gets there
        const V3 from = physics::softPoint(*frame->body, s.bulletPlace);
        const V3 speed = at_->root().speed().linear;
        const f32 t = leadTime(at_->middle() - from, speed, worldSpeed().linear, s.bulletSpeed);
        const f32 x = t * speed.x, y = t * speed.y, z = t * speed.z;
        const V3 now = at_->root().place().position;
        lookAt(*frame->body, {x + now.x, y + now.y, z + now.z}, s.turnRate);
    }

    void ahead() {  // 0xe69c0
        const Shared& s = data();
        const physics::Q4 car = pack()->holder()->root().place().turn;
        turnTo(*frame->body, s.level ? car : bringZThenX({0, 0, 1}, axisX(car)), s.turnRate);
    }

    void spitShell() {  // 0xe6f60
        const Shared& s = data();
        const physics::Pose place = physics::softPose(*frame->body, {s.shellPlace, {}});
        const V3 speed = aside(world.random, s.shellSpeed, s.shellSpeedSpread);
        const V3 turning = aside(world.random, s.shellTurning, s.shellTurningSpread);
        throwBatch(world, s.shell, place, {rotate(place.turn, speed), rotate(place.turn, turning)});
    }

    void flare() {  // 0xe7430
        if (!flash_) return;
        const Shared& s = data();
        const auto turned = [&](int32_t signal) {
            const f32 by = aside(world.random) * static_cast<double>(3.1415927f);
            flash_->setSignal(signal >= 0 && signal <= 3 ? signal + 1 : 0, by.value());
        };
        turned(s.flashSignal);
        turned(s.plumeSignal);
        // HD 16bb78–16bc54, PS2 2e25a0. The later flash has just
        // the root. Its own soft shape takes the impulse along Z.
        if (flash_->active && flash_->shared->data.layout != pita::Layout::Xbox) {
            auto& body = world.space->softBodies().force(*flash_->root().body);
            spring(body, {500, 1});
            const f32 fraction = world.random.next() * 3.0518509447574615e-05f;
            body.grow({1, 1, static_cast<double>(fraction) * 5 + 1});
            flash_->hidden = false;
            return;
        }
        physics::SoftBody* body = flash_->active ? world.space->softBodies().bend(*flash_->root().body->children.front()) : nullptr;
        if (body) {
            spring(*body, {500, 1});
            const f32 size = world.random.next() * static_cast<double>(0.00015259255f) + 1.0;
            physics::SoftPoints push{{2, physics::SoftForm::Curved}, std::vector<V3>(7)};
            push.at[3].z = size * 0.5;
            push.at[4].z = push.at[5].z = push.at[6].z = size;
            body->push(push, f32(body->spring.way / (world.space->softBodies().time.rate - body->spring.speed)));
        }
        flash_->hidden = false;
    }

    void bullet() {  // 0xe7760
        const Shared& s = data();
        lastBullet_ = world.time();
        flare();
        // HD 0x16bc90, PS2 0x2e1f60. Constant speed and muzzle offset, independent of the aiming point.
        const bool later = world.setup.rules.overdrive();
        f32 fast = s.bulletSpeed;
        if (!later) fast = world.random.next() * static_cast<double>(s.bulletSpeedSpread) * static_cast<double>(3.051851e-05f) + s.bulletSpeed;
        const physics::Pose place = physics::softPose(*frame->body, {later ? V3{3, 0, 0} : s.bulletPlace, {}});
        const V3 own = later ? frame->speed().linear : worldSpeed().linear, way = axisX(place.turn);
        const V3 speed{fast * way.x + own.x, fast * way.y + own.y, fast * way.z + own.z};
        const world::Ref<world::Pack> made = throwBatch(world, s.bullet, place, {speed, {}}, !later);
        if (made) world::Births::record(pack(), *made, s.bullet);
        const world::Pack* on = pack()->holder();
        // Both cannons hang directly on the car, alongside the rotor.
        const bool mounted = later && s.name == 17;
        Weapon* ship = mounted ? carrier() : nullptr;
        if (made) {
            made->sendSpawned(frame.get(), ship ? ship : this);
            if (later) made->activateNow();  // PS2 0x2e1f60 calls 0x195160
        }
        if (made && on) world.space->ignore(*on->body, *made->body, 1);
        if (const auto* sound = dynamic_cast<const world::Resource*>(s.sound.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
        if (!mounted && --left_ < 1) empty();  // the gunship runs on time alone
    }

    world::Weak<world::Pack> flash_;      // +1c
    world::Weak<world::Pack> at_;         // +20
    f32 spin_, faster_;                   // +24, +2c: of the barrels, and by how much in a step
    float lastBullet_ = 0, taken_ = 0;    // +30, +38
    bool firing_ = false;                  // +3c
    bool broken_ = false, stuck_ = false;  // +44, +45: the car is
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_GatlingGun, rerun::funcs::GatlingShared, rerun::funcs::GatlingGun);
}
