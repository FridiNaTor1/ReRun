// The mortar: turns and lifts its barrel so that a shell comes down where the target will be, seconds later; without a target ahead of the car
#include <algorithm>
#include <cmath>

#include "funcs/delayed_load.h"
#include "funcs/explosion.h"
#include "funcs/later_aim.h"
#include "funcs/pull.h"
#include "funcs/throw.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct MortarShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string shell;                           // +60
    int32_t liftSignal = 0, turnSignal = 0;      // +68, +6c
    std::array<world::Scalar, 2> turns{}, lifts{};  // +70, +78: from, to
    V3 ahead;                                    // +80: where it aims without a target, seen from the weapon
    float flight = 1;                            // +8c
    float delay = 0, reload = 0;                 // +90, +94
    int32_t startAmmo = 0;                       // +98
    float shrinkTime = 0;                        // +9c
    float buzzerDelay = 0;                       // +a0
    V3 rumble;                                   // +a4: strong, weak, seconds
    world::Ref<world::Object> loading, shot, ownShot, buzzer;  // +b0, +b8, +c0, +c8
    world::MessageList fired, landing;           // +d0; +d8: from where it aims
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_shellPid", shell), f("m1_pitchSignalId", liftSignal), f("m1_yawSignalId", turnSignal), f("m1_yawRange", turns), f("m1_pitchRange", lifts);
        f("m1_defaultTargetLc", ahead), f("m1_flightTime", flight), f("m1_fireDelay", delay), f("m1_reloadTime", reload), f("m1_startAmmo", startAmmo);
        if (world.setup.rules.overdrive()) {
            delay = 1.0f / 60;  // PS2 0x2ec600
            nearest = 8, farthest = 70, shotSpeed = 48;
            aside = above = 0x1.3ccfa4p+1f, tolerance = 0x1.881148p+2f;
        }
        f("m1_shrinkTime", shrinkTime), f("m1_abortBuzzerDelay", buzzerDelay), f("m1_fireRumble", rumble);
        f("m1_loadSound", loading), f("m1_fireSound", shot), f("m1_playerFireSound", ownShot), f("m1_abortSound", buzzer);
        f("m1_fireMsgs", fired), f("m1_atTargetMsgs", landing);
    }
};

class Mortar final : public DelayedLoadWeapon {
public:
    using DelayedLoadWeapon::DelayedLoadWeapon;  // ready +1c, stock +20

    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().startAmmo)}; }

    void packActive(bool active) override {  // 0xe4ba0
        if (active) {
            later<&Mortar::take>(0);
        } else {  // 0xe4a10
            ready_ = false;
            never<&Mortar::loadNext>(), never<&Mortar::thrownAway>(), never<&Mortar::fly>();
        }
        DelayedLoadWeapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe49d0
        if (message.kind == world::MessageKind::SetSwitch && static_cast<const world::SetSwitch&>(message).value == 1) shoot();
        Func::receive(message, delivery);
    }

    void step() override {  // 0xe4a40
        if (!ready_) return;
        const Shared& s = data();
        if (world.setup.rules.overdrive()) {  // PS2 0x2ec460
            const V3 way = rotateBack(pack()->root().place().turn, shootAt(*holder()));
            if (s.turnSignal >= 0 && s.turnSignal <= 3)
                pack()->setSignal(s.turnSignal + 1, physics::arcTangent(way.y, way.x));
            if (s.liftSignal >= 0 && s.liftSignal <= 3)
                pack()->setSignal(s.liftSignal + 1, physics::arcTangent(std::sqrt(way.x * way.x + way.y * way.y), way.z));
            return;
        }
        const world::Pack* at = target();
        const bool there = at && at->active;
        const V3 way = (there ? at->root().speed().linear : worldSpeed().linear) * static_cast<double>(s.flight);
        aim_ = (there ? at->middle() : point(pack()->root().place(), s.ahead)) + way;
        turnBarrel();
    }

    void state(world::StateHash& h) const override {
        DelayedLoadWeapon::state(h);
        h.add(ready_), h.add(loaded_), h.add(left_), h.add(lastShot_), h.add(felt_), h.add(aim_);
    }

private:
    using Shared = MortarShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    template <void (Mortar::*what)()>
    static void call(world::World&, world::Object* self, int) {
        (static_cast<Mortar*>(self)->*what)();
    }
    template <void (Mortar::*what)()>
    void later(float seconds) {
        world.after(seconds, {&call<what>, this, 0});
    }
    template <void (Mortar::*what)()>
    void never() {
        world.forget(this, &call<what>);
    }

    void play(const world::Ref<world::Object>& which, const V3& from) const {
        if (const auto* sound = dynamic_cast<const world::Resource*>(which.get())) world.hear(*this, {&sound->data, from, {}});
    }

    void take() {  // 0xe3f70
        if (packInactive) return;
        loadAmmo(data().startAmmo);
        ready_ = loaded_ = true;
        lastShot_ = 0;
        aim_ = {};
        growOut(data().shrinkTime);
        pack()->hidden = false;
    }

    void loadNext() {  // 0xe3f00
        if (packInactive || left_ <= 0) return;
        loaded_ = true;
        play(data().loading, worldPoint());
    }

    void turnBarrel() {  // 0xe4240: along the way that the shell will start on
        const Shared& s = data();
        const double square = static_cast<double>(s.flight) * s.flight, by = 1.0 / s.flight;
        const V3 pull = gravity(), from = worldPoint();
        const f32 fallX = pull.x * -0.5 * square, fallY = pull.y * -0.5 * square, fallZ = f32(pull.z * -0.5) * square;
        const f32 x = static_cast<double>(fallX) - from.x + aim_.x, z = static_cast<double>(fallZ) - from.z;
        const V3 way = rotateBack(pack()->root().place().turn, {x * by, (static_cast<double>(fallY) - from.y + aim_.y) * by, (static_cast<double>(z) + aim_.z) * by});
        const auto within = [&](double angle, const std::array<world::Scalar, 2>& range) {
            const float low = world.number(range[0]), high = world.number(range[1]);
            if (angle >= high) angle = high;
            return angle > low ? f32(angle).value() : low;
        };
        const auto turn = [&](int32_t signal, float angle) {
            if (signal >= 0 && signal <= 3) pack()->setSignal(signal + 1, angle);
        };
        turn(s.turnSignal, within(physics::arcTangent(way.y, way.x), s.turns));
        turn(s.liftSignal, within(physics::arcTangent(std::sqrt(way.y * way.y + way.x * way.x), way.z), s.lifts));
    }

    // What pulls at a shell; before the first one it takes it for 25 times as heavy
    V3 gravity() const {
        const V3 pull = world.gravity();
        return {pull.x * felt_, pull.y * felt_, pull.z * felt_};
    }

    void shoot() {  // 0xe4750
        if (!ready_) return;
        const Shared& s = data();
        const world::Pack* on = pack()->holder();
        const world::Camera* camera = world.cameraOf(on);
        if (!loaded_) {
            if (camera && s.buzzerDelay < static_cast<double>(world.time()) - lastShot_) play(s.buzzer, camera->place.position);
            return;
        }
        lastShot_ = world.time();
        loaded_ = false;
        later<&Mortar::fly>(s.delay);
        world.send(lists().fired, this, frame.get(), nullptr);
        if (camera) play(s.ownShot, camera->place.position);
        if (--left_ > 0) later<&Mortar::loadNext>(s.reload);
        play(s.shot, worldPoint());
        // The car goes down at the back
        if (physics::SoftBody* body = on ? world.space->softBodies().bend(*on->root().body) : nullptr) {
            const V3& half = body->shape->half;
            spring(*body, {1000, 0.1f});
            physics::SoftPoints push{{0, physics::SoftForm::Curved}, std::vector<V3>(7)};
            push.at[0].y = half.y * -0.25;
            push.at[1].y = half.y * 0.25;
            push.at[2].z = -half.z;
            body->push(push, f32(body->spring.way / (world.space->softBodies().time.rate - body->spring.speed)));
        }
        world.shakePad(pack()->rootPack(), s.rumble.x.value(), s.rumble.y.value(), s.rumble.z.value(), 6);
    }

    // HD 0x17a468, PS2 0x2ebff0 and 0x2ec9d0. Velocity relative to the car, within thirty degrees of the barrel.
    V3 shootAt(const world::Pack& owner) {
        const auto& car = owner.root();
        const V3 from = worldPoint(), own = car.speed().linear;
        const V3 ahead = rotate(car.place().turn, {0.866f, 0, 0.5});
        const world::Pack* at = target();
        if (at && !at->active) at = nullptr;
        aim_ = at ? at->middle() : point(car.place(), {48, 0, 0});
        V3 way = aim_ - from;
        if (dot(way, way) == 0) return ahead * 29;
        if (at) {
            way = throwAt(owner, from, own, *at, 58);
        } else {
            const double flight = std::sqrt(dot(way, way)) / 58;
            normalize(way);
            way = way * 58 - world.gravity() * (flight * 0.5);
        }
        const double fast = std::sqrt(dot(way, way));
        normalize(way);
        return notFarFrom(ahead, way) * std::clamp(fast, 29.0, 87.0);
    }

    void fly() {  // 0xe4460
        if (packInactive) return;
        const Shared& s = data();
        world::Pack* on = pack()->holder();
        const bool later = world.setup.rules.overdrive() && on;
        physics::Motion speed;
        if (later) speed.linear = shootAt(*on) + on->root().speed().linear;
        if (const auto made = throwBatch(world, s.shell, worldPlace(), speed, !later)) {
            world::Births::record(pack(), *made, s.shell);
            made->sendSpawned(on ? pack()->body->root().parent->owner : nullptr, this);
            if (auto* exploder = dynamic_cast<Exploder*>(made->find("jh_Exploder", false))) exploder->by = on, exploder->weapon = this;
            if (later) {
                // PS2 0x2ec9d0 calls 0x195160. The shell moves before this step ends.
                made->activateNow();
                world.space->ignore(*on->body, *made->body, 0.25);
            } else {
                felt_ = made->root().body->body->gravity;
                const V3 start = lob(world, *made, aim_, s.flight);
                const f32 fast = std::sqrt(start.y * start.y + start.x * start.x + start.z * start.z);
                made->setSpeed({axisX(worldPlace().turn) * static_cast<double>(fast), {}});
                if (on) world.space->ignore(*on->body, *made->body, 5);
            }
        }
        const world::Delivery there{{aim_, worldPlace().turn}, {}, nullptr, nullptr};
        world.send(lists().landing, this, frame.get(), &there);
        if (left_ < 1) empty();
    }

    void empty() {  // 0xe40d0
        shrink({0, 0, 0}, data().shrinkTime);
        later<&Mortar::thrownAway>(data().shrinkTime);
        never<&Mortar::loadNext>();
    }
    void thrownAway() {  // 0xe4710
        if (packInactive) return;
        never<&Mortar::loadNext>(), never<&Mortar::fly>();
        pack()->detachLater(true);
        ready_ = false;
    }

    bool loaded_ = false;                  // +1d
    float lastShot_ = 0;                   // +24
    f32 felt_ = 25.0;                      // +28: gravity times this
    V3 aim_;                               // +38
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Mortar, rerun::funcs::MortarShared, rerun::funcs::Mortar);
}
