// Throws what lies loaded on it: a grenade, a stick of dynamite, a mine. The arm swings (or not), lets go one step later, and loads the next
#include <algorithm>
#include <cmath>
#include <optional>

#include "funcs/chance.h"
#include "funcs/delayed_load.h"
#include "funcs/explosion.h"
#include "funcs/grenade.h"
#include "funcs/later_aim.h"
#include "funcs/mine_layer.h"
#include "physics/constraints.h"
#include "funcs/pull.h"
#include "funcs/steer.h"
#include "funcs/throw.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

namespace {
constexpr float kDegree = 0.017453292f;  // 0x27d020

struct LauncherShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string projectile;                        // +60
    float fireDelay = 0;                           // +68: never read
    float buzzerDelay = 0;                         // +6c: so long after a throw it stays silent when nothing is loaded
    int32_t startAmmo = 0;                         // +70
    float reloadTime = 0;                          // +74
    bool grows = false;                            // +78: the new one, from nothing
    float upward = 0, sideways = 0;                // +7c, +80: degrees
    float speed = 0, speedSpread = 0;              // +84, +88
    V3 turning, turningSpread;                     // +8c, +98
    bool inherits = false;                         // +a4: the speed of the car
    V3 loadPlace, loadTurn;                        // +a8, +b4: seen from the root
    float passesOwner = 0;                         // +c0: so long it does not touch the car
    world::Ref<world::Object> sound, buzzer, loading;  // +c4, +cc, +d4
    float sizeTime = 0;                            // +dc
    bool holds = false, swings = false;            // +e0: the trigger may stay pulled; +e1: throws with its arm
    float windUpAngle = 0, launchAngle = 0, overAngle = 0;                 // +e4
    float windUpTime = 0, launchTime = 0, overTime = 0, resetTime = 0;     // +f0
    float shortFall = 0;                           // +100: this part of the way is missing
    float turnRate = 0;                            // +104
    world::MessageList started;                    // +108
    bool leads = false;                            // +110: aims where the target will be
    float computerWaits = 0;                       // +114: before the computer may shoot

    world::MessageList loadMessages, fireMessages;
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        if (f.has("m1_projectileFuncId")) {
            int32_t slotId = 0;
            float alternate = 0, centre = 0, recoil = 0, inflation = 0;
            f("m1_projectilePid", projectile), f("m1_projectileFuncId", slotId), f("m1_startAmmo", startAmmo);
            f("m1_reloadDelay", reloadTime), f("m1_alternateReloadDelay", alternate), f("m1_loadLc", loadPlace);
            f("m1_launchVelocity", speed), f("m1_aimVelocity", turnRate), f("m1_centerVelocity", centre), f("m1_recoilThrust", recoil);
            f("m1_inflateTime", sizeTime), f("m1_loadInflateTime", inflation);
            f("m1_loadMsgs", loadMessages), f("m1_fireMsgs", fireMessages);
            grows = inherits = holds = leads = true;
            passesOwner = 1;
            return;
        }
        f("m1_projectilePid", projectile), f("m1_fireDelay", fireDelay), f("m1_buzzerDelay", buzzerDelay);
        f("m1_startAmmo", startAmmo), f("m1_reloadTime", reloadTime), f("m1_reflateLoad", grows);
        f("m1_verticalAngle", upward), f("m1_horizontalAngle", sideways);
        f("m1_launchLinSpeedBase", speed), f("m1_launchLinSpeedOffset", speedSpread);
        f("m1_launchAngSpeedBase", turning), f("m1_launchAngSpeedOffset", turningSpread);
        f("m1_inheritGsv", inherits), f("m1_loadPosition", loadPlace), f("m1_loadOrientation", loadTurn);
        f("m1_loadCancelCollisionTime", passesOwner);
        f("m1_launchSound", sound), f("m1_buzzerSound", buzzer), f("m1_loadSound", loading);
        f("m1_sizeTime", sizeTime), f("m1_canHoldTrigger", holds), f("m1_doThrowCycle", swings);
        f("m1_windUpAngle", windUpAngle), f("m1_launchAngle", launchAngle), f("m1_overextendAngle", overAngle);
        f("m1_windUpTime", windUpTime), f("m1_launchTime", launchTime), f("m1_overextendTime", overTime), f("m1_resetTime", resetTime);
        f("m1_shortFallPercent", shortFall), f("m1_orientSpeed", turnRate), f("m1_startFiringMsgs", started);
        f("m1_adjustForVelocity", leads), f("m1_aiDeployDelay", computerWaits);
        if (world.setup.rules.overdrive()) {
            // The later mine layer and grenade launcher have different planner fields.
            if (name == 22) {
                nearest = 0, farthest = 32, shotSpeed = 64;
                aside = above = 0x1.bb67aep+0f, tolerance = 0x1.affffep+6f;
                loadPlace = {0, 0, 0.5};  // DS2 dwNuclearMineLayer
            } else if (name == 10) {
                farthest = 64, shotSpeed = 48;
                leads = true, shortFall = 0;
                aside = above = 0x1.ddb3d6p+1f, tolerance = 0x1.bdb3d4p+1f;
            } else if (name == 4) {
                nearest = 4, farthest = shotSpeed = 32;
                aside = above = 0x1.6af646p+2f, tolerance = 0x1.014eb6p+7f;
                reloadTime = 0, passesOwner = 1;
            }
        }
    }
};
}  // namespace

class Launcher final : public DelayedLoadWeapon {
public:
    using DelayedLoadWeapon::DelayedLoadWeapon;  // ready +1c, stock +20

    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().startAmmo)}; }

    void packActive(bool active) override {  // 0xe3bf0
        if (!active) away();
        DelayedLoadWeapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe3a80
        const Shared& s = data();
        if (message.kind == world::MessageKind::Spawned) {
            later<&Launcher::take>(mineLayer() ? 0 : 0.1f);
        } else if (message.kind == world::MessageKind::SetSwitch) {
            if (!ready_) return;
            const uint8_t value = static_cast<const world::SetSwitch&>(message).value;
            if (value == 1) {
                if (!s.holds && pulled_) return;
                pulled_ = true;
                if (phase_ == Ready) {
                    if (!pack()->holder()->player && world.time() < static_cast<double>(s.computerWaits) + since_) return;
                    world.send(lists().started, this, frame.get());
                    if (s.swings) go(WindUp, 0, f32(s.windUpAngle * static_cast<double>(kDegree)), s.windUpTime);
                    else launch();
                }
            } else if (value == 0) {
                pulled_ = false;
            }
        } else if (message.kind == world::MessageKind::Damage) {
            if (!ready_) return;
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!broken_ && !stiff_) {
                if (state == 2) stiff_ = true;
                else if (state == 4) broken_ = true;
            } else if (state == 0) {
                broken_ = stiff_ = false;
            }
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xe38a0
        if (!ready_ || broken_) return;
        const Shared& s = data();
        const V3 from = physics::softPoint(*frame->body, s.loadPlace);
        physics::Frame& root = *pack()->root().body;
        // The Xbox's Nuclear Mine has an empty second frame to turn here ("dummy dof do not remove"). The later one has none, and what hangs on it is the mine
        if (pack()->frames.size() > 1) {
            physics::Frame& arm = *root.children.front();
            const std::optional<Aim> at = !stiff_ && s.aims ? aimFrom(from, s.speed) : std::nullopt;
            if (at) lookAt(arm, at->point, s.turnRate);
            else turnTo(arm, root.parent->pose.turn, s.turnRate);
        }
        if (phase_ == Ready || stiff_) return;
        const double gone = static_cast<double>(world.time()) - since_;
        if (lasts_ <= 0) angle_ = to_;
        else angle_ = std::clamp(f32(gone / lasts_).value(), 0.0f, 1.0f) * (static_cast<double>(to_) - from_) + from_;
        pack()->setSignal(1, angle_.value());
        if (!(gone >= lasts_)) return;
        const auto degrees = [](float v) { return f32(v * static_cast<double>(kDegree)); };
        switch (phase_) {
            case Coming:
            case Back: go(Ready, angle_, 0, 0); return;
            case WindUp: go(Swing, degrees(s.windUpAngle), degrees(s.launchAngle), s.launchTime); return;  // 0xe2970
            case Swing:
                later<&Launcher::launch>(world.stepLength());
                go(Over, degrees(s.launchAngle), degrees(s.overAngle), s.overTime);  // 0xe29b0
                return;
            case Over: go(Back, degrees(s.overAngle), 0, s.resetTime); return;  // 0xe29f0
            case Ready: return;
        }
    }

    void state(world::StateHash& h) const override {
        DelayedLoadWeapon::state(h);
        h.add(ready_), h.add(pulled_), h.add(broken_), h.add(stiff_), h.add(left_), h.add(lastShot_), h.add(loaded_), h.add(flying_);
        h.add(static_cast<uint32_t>(phase_)), h.add(since_), h.add(angle_), h.add(to_), h.add(lasts_), h.add(from_);
    }

private:
    using Shared = LauncherShared;
    enum Phase : uint8_t { Coming = 1, Ready, WindUp, Swing, Over, Back };
    bool mineLayer() const { return world.setup.rules.overdrive() && data().name == 22; }
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    template <void (Launcher::*what)()>
    static void call(world::World&, world::Object* self, int) {
        (static_cast<Launcher*>(self)->*what)();
    }
    template <void (Launcher::*what)()>
    void later(float seconds) {
        world.after(seconds, {&call<what>, this, 0});
    }
    template <void (Launcher::*what)()>
    void never() {
        world.forget(this, &call<what>);
    }

    void go(Phase phase, const f32& from, const f32& to, float seconds) {
        phase_ = phase, from_ = from, to_ = to, lasts_ = seconds, since_ = world.time();
    }

    void play(const world::Ref<world::Object>& which) const {
        if (const auto* sound = dynamic_cast<const world::Resource*>(which.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
    }

    void away() {  // 0xe3410
        never<&Launcher::take>(), never<&Launcher::reload>(), never<&Launcher::letGo>();
        for (const world::Weak<world::Pack>& one : {flying_, loaded_})
            if (one && one->active) one->setDamage(5);
        ready_ = pulled_ = false;
    }

    void take() {  // 0xe33b0
        if (packInactive) return;
        loadAmmo(data().startAmmo);
        ready_ = true;
        broken_ = stiff_ = false;
        lastShot_ = 0;
        if (mineLayer()) {
            phase_ = Ready;
            loaded_ = loadMineRound(*this, data().projectile, data().loadPlace);
            return;
        }
        growOut(data().sizeTime);
        pack()->hidden = false;
        reload();
        angle_ = 0;
        go(Coming, 0, 0, data().sizeTime);
    }

    void reload() {  // 0xe3180
        world::Pack* on = pack()->holder();
        if (!ready_ || packInactive || !on || !on->active) return;
        const Shared& s = data();
        // PS2 0x2df0b0 seats a crossbow bolt without a local turn.
        const physics::Pose place{s.loadPlace, world.setup.rules.overdrive() && s.name == 10 ? physics::Q4{} : physics::along(s.loadTurn)};
        const world::Ref<world::Pack> made = throwBatch(world, s.projectile, physics::softPose(*frame->body, place), worldSpeed());
        if (made) {
            if (s.name != 4) world::Births::record(pack(), *made, s.projectile);
            made->sendSpawned(frame.get(), this);
        }
        loaded_ = made.get();
        if (!made) return;
        if (auto* exploder = dynamic_cast<Exploder*>(made->find("jh_Exploder", false))) exploder->by = on, exploder->weapon = this;
        if (s.grows)
            if (physics::SoftBody* body = world.space->softBodies().bend(*made->root().body)) {  // 0xd2bf0
                body->scale({0, 0, 0});
                spring(*body, {30, 5});
            }
        world.space->fade(*made->body, true);
        made->attachLater(*frame, place);
        play(s.loading);
        if (!s.loadMessages.empty()) world.send(lists().loadMessages, this, frame.get());
    }

    void launch() {  // 0xe35b0
        if (packInactive || !frame || !frame->body->active || left_ <= 0) return;
        const Shared& s = data();
        const world::Ref<world::Pack> it = loaded_.get();
        world::Pack* on = pack()->holder();
        if (!it || !it->active || !it->shallBeActive) {
            if (world.cameraOf(on) && static_cast<double>(s.buzzerDelay) + lastShot_ < world.time()) play(s.buzzer);
            return;
        }
        if (mineLayer()) {
            // Release detaches the launcher now. Its step can still run
            // before deactivation, with no parent frame to aim from.
            ready_ = false;
            left_ = 0;
            loaded_ = nullptr;
            return releaseMine(*this, *it, s.projectile);
        }
        if (s.name == 4) world::Births::record(pack(), *it, kGrenadeEvent);
        notifyLaunch(*it);
        const bool bolt = world.setup.rules.overdrive() && s.name == 10;
        if (bolt) it->detach(false);  // PS2 0x2de650 releases before selecting the launch speed
        else it->detachLater(false);
        world.space->ignore(*it->body, *on->body, s.passesOwner);
        flying_ = it.get(), loaded_ = nullptr;
        if (bolt) {
            world.space->fade(*it->body, false);
            const V3 from = it->root().place().position;
            if (const auto at = aimFrom(from, s.speed)) {  // PS2 0x2dee00, 0x317a30, 0x317890
                const V3 gravity = world.gravity() * it->root().body->body->gravity;
                const V3 velocity = (at->point - from) * (1.0 / at->seconds) - gravity * (0.5 * at->seconds);
                throwWith(*it, {velocity, {}}, 5);
            } else {  // PS2 0x2def60
                throwWith(*it, {worldSpeed().linear + axisX(worldPlace().turn) * static_cast<double>(s.speed), {}}, 9);
            }
            flying_ = nullptr;
        } else if (world.setup.rules.overdrive() && s.name == 4) {
            // HD 0x6ed38, PS2 0x28a1c4. Preserve the car velocity at release, before detaching.
            const V3 from = it->root().place().position;
            struct Release final : world::Object {
                using Object::Object;
                world::Ref<world::Pack> round;
                physics::Motion speed;
            };
            const world::Ref<Release> release = new Release(world);
            release->round = it;
            auto& speed = release->speed;
            V3 way = axisX(on->root().place().turn);
            if (const auto* at = target()) way = notFarFrom(way, shotAt(*on, from, {}, *at, s.shotSpeed).way);
            speed.linear = physics::speedAt(*on->root().body, from) + way * 32 + V3{0, 0, 4};
            speed.angular = axisY(it->root().place().turn) * 4;
            world.later({[](world::World& w, Object* object, int) {
                             auto& r = static_cast<Release&>(*object);
                             if (!r.round->active) return;
                             w.space->fade(*r.round->body, false);
                             r.round->setSpeed(r.speed);
                         }, release, 0});
            flying_ = nullptr;
        } else {
            later<&Launcher::letGo>(world.stepLength());
        }
        play(s.sound);
        if (!s.fireMessages.empty()) world.send(lists().fireMessages, this, frame.get());
        lastShot_ = world.time();
        if (--left_ <= 0) return empty();
        later<&Launcher::reload>(s.reloadTime);
        world.send(lists().whenFired, this, &pack()->root());
    }

    void empty() {  // 0xe34c0
        shrink({0, 0, 0}, data().sizeTime);
        later<&Launcher::thrownAway>(data().sizeTime);
        never<&Launcher::reload>();
    }
    void thrownAway() {  // 0xe3300
        if (packInactive) return;
        never<&Launcher::reload>();
        pack()->detachLater(true);
    }

    void letGo() {  // 0xe3330
        const world::Ref<world::Pack> it = flying_.get();
        if (packInactive || !it || !it->active || !it->shallBeActive) return;
        world.space->fade(*it->body, false);
        if (data().aims) throwAt(*it);
        else throwAhead(*it);
        flying_ = nullptr;
    }

    void throwAt(world::Pack& it) {  // 0xe3070
        const Shared& s = data();
        const f32 fast = aside(world.random) * s.speedSpread + s.speed;
        if (const std::optional<Aim> at = aimFrom(it.root().place().position, fast.value())) lob(world, it, at->point, at->seconds);
        else throwAhead(it);
    }

    void throwAhead(world::Pack& it) {  // 0xe2a90
        const Shared& s = data();
        physics::Motion speed;
        if (s.inherits) speed = pack()->holder()->root().speed();
        physics::Q4 turn = worldPlace().turn;
        turnAbout(turn, 2, f32(s.sideways * static_cast<double>(kDegree)));
        turnAbout(turn, 1, f32(-(s.upward * static_cast<double>(kDegree))));
        const f32 fast = aside(world.random) * s.speedSpread + s.speed;
        const V3 way = axisX(turn);
        const f32 z = fast * way.z;
        speed.linear = {fast * way.x + speed.linear.x, fast * way.y + speed.linear.y, static_cast<double>(z) + speed.linear.z};
        speed.angular = rotate(turn, aside(world.random, speed.angular + s.turning, s.turningSpread));
        throwWith(it, speed, 9);
    }

    struct Aim {
        V3 point;
        float seconds;
    };
    // 0xe2db0: where to throw so that it meets the target, and how long that takes
    std::optional<Aim> aimFrom(const V3& from, float fast) const {
        const world::Pack* at = target();
        if (!at) return {};
        const Shared& s = data();
        V3 to = at->middle();
        const double exact = static_cast<double>(to.x) - from.x;
        const V3 way = to - from;
        double seconds;
        if (s.leads) {
            const V3& v = at->root().speed().linear;
            const f32 k = 1.0 / (static_cast<double>(fast) * fast);
            const f32 a = (v.x * v.x + v.y * v.y + v.z * v.z) * k - 1.0;
            const double half = (way.z * v.z + way.y * v.y + way.x * v.x) * k;
            const f32 b = half + half;
            const double under = b * b - (way.x * way.x + way.y * way.y + way.z * way.z) * k * a * 4.0;
            if (under < 0) return {};
            const f32 when = (-static_cast<double>(b) - std::sqrt(static_cast<double>(f32(under)))) / (static_cast<double>(a) + a);
            const f32 z = when * v.z;
            to = {when * v.x + to.x, when * v.y + to.y, static_cast<double>(z) + to.z};
            seconds = when;
        } else {
            seconds = std::sqrt(exact * exact + way.y * way.y + way.z * way.z) / fast;
        }
        if (!(seconds > 0)) return {};
        if (s.shortFall < 1) {
            const double part = 1.0 - s.shortFall;
            const f32 x = (static_cast<double>(to.x) - from.x) * part, y = (static_cast<double>(to.y) - from.y) * part;
            const f32 z = static_cast<double>(to.z) - from.z;
            to = {static_cast<double>(x) + from.x, static_cast<double>(y) + from.y, z * part + from.z};
            seconds *= part;
        }
        return Aim{to, static_cast<float>(seconds)};
    }

    bool pulled_ = false;                             // +1d
    bool broken_ = false, stiff_ = false;             // +1e, +1f: the car is, in the states 4 and 2
    float lastShot_ = 0;                              // +24
    world::Weak<world::Pack> loaded_, flying_;        // +28, +2c
    Phase phase_ = Coming;                            // +30
    float since_ = 0;                                 // +34
    f32 angle_, to_;                                  // +38, +3c
    float lasts_ = 0;                                 // +40
    f32 from_;                                        // +44
};

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_ProjectileLauncher, rerun::funcs::LauncherShared, rerun::funcs::Launcher);
}
