// The rocket booster and the wings of the space arenas: as long as it burns the car flies, steered like an aeroplane. The trigger lets the rocket itself go
#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/flight.h"
#include "funcs/moves.h"
#include "funcs/weapon.h"
#include "funcs/wishes.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "physics/swing.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

constexpr float kDegree = 0.017453292f;  // 0x27d020

// Every group of three: at full reverse, at rest, at full thrust
struct FlightShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    float seconds = 0;                       // +60
    int32_t thrustSignal = 0;                // +64
    V3 thrusts, yaws, pitches, rolls;        // +68, +74, +80, +8c: accelerations
    float mostRoll = 0;                      // +98: degrees
    V3 stabilizes;                           // +9c: back from a roll, for each radian
    V3 burns;                                // +a8: seconds that a second costs
    V3 slows, slowsTurning;                  // +b4, +c0
    bool invertsPitch = false, level = false;  // +cc; +cd: up and to the side whatever it has rolled
    V3 trim;                                 // +d0
    V3 rumblesLeft, rumblesRight;            // +dc, +e8
    float sizeTime = 0;                      // +f4
    world::MessageList triggered;            // +f8
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_startAmmo", seconds), f("m1_thrustOutSignalId", thrustSignal), f("m1_thrusts", thrusts), f("m1_yawRates", yaws), f("m1_pitchRates", pitches);
        f("m1_rollRates", rolls), f("m1_maxRoll", mostRoll), f("m1_stabilizeRates", stabilizes), f("m1_ammoBurnRates", burns), f("m1_linKds", slows);
        f("m1_angKds", slowsTurning), f("m1_invertPitch", invertsPitch), f("m1_ignoreRoll", level), f("m1_trim", trim);
        if (world.setup.rules.overdrive() && name == 25) burns = {0, 0, 1};
        f("m1_flightRumblesLeft", rumblesLeft), f("m1_flightRumblesRight", rumblesRight), f("m1_sizeTime", sizeTime), f("m1_triggerMsgs", triggered);
    }
};

class FlightController final : public Weapon, public world::FlightGear {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = value; }
    Ammo ammo() const override { return {Ammo::Time, left_, data().seconds}; }

    void packActive(bool active) override {  // 0xe8ea0
        if (active) {
            if (later() && pack()->root().body->parent) take(world, this, 0);  // PS2 0x2e0a80
            else world.after(0, {&take, this, 0});
        } else {  // 0xe8e60
            world.forget(this, &take), world.forget(this, &gone);
            if (std::exchange(ready_, false) && flies_) land();
        }
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe8b40
        if (later()) {  // PS2 0x2e0880
            if (message.kind == world::MessageKind::SetSwitch && !data().triggered.empty()) world.send(static_cast<Shared&>(*shared).triggered, this, frame.get(), nullptr);
            if (message.kind == world::MessageKind::Damage && !ready_) return;
        }
        if (message.kind == world::MessageKind::Damage) {
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!broken_ && (state == 3 || state == 4)) broken_ = true, setCanFly(car_.get(), false);  // 0xe8ac0
            else if (broken_ && state == 0) broken_ = false;  // later ones: step() lets it fly again at once
        }
        Func::receive(message, delivery);
    }

    void step() override;  // 0xe8250

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(ready_), h.add(flies_), h.add(broken_), h.add(left_), h.add(car_);
    }

private:
    using Shared = FlightShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    bool later() const { return world.setup.rules.overdrive(); }

    static void take(world::World&, Object* object, int) {  // 0xe8bb0
        auto* self = static_cast<FlightController*>(object);
        if (self->packInactive) return;
        const physics::Frame* on = self->pack()->root().body->parent;
        if (!on) return;
        world::Pack* car = self->pack()->holder();
        self->ready_ = true;
        self->flies_ = self->broken_ = false;
        self->left_ = self->data().seconds;
        self->car_ = car;
        if (auto* exploder = dynamic_cast<Exploder*>(self->pack()->find("jh_Exploder", false))) exploder->by = car, exploder->weapon = self;
        self->growOut(self->data().sizeTime);
        self->pack()->hidden = false;
        self->flies_ = true;  // 0xe8a40
        setCanFly(car, true);
        if (!self->later()) dropOtherWings(*car, *self->pack());
    }

    void land() {  // 0xe8160
        flies_ = false;
        if (!later()) signal(0);
        if (car_ && car_->active) setCanFly(car_.get(), false);
    }

    void end() override { empty(); }
    void empty() {  // vtable +38, 0xe8d60; PS2 0x2df980
        world.forget(this, &take);
        if (!ready_) return;
        if (later()) ready_ = false;
        if (flies_) land();
        shrink({0, 0, 0}, data().sizeTime);
        world.after(data().sizeTime, {&gone, this, 0});
    }
    static void gone(world::World&, Object* object, int) {  // 0xe7ec0
        auto* self = static_cast<FlightController*>(object);
        if (self->packInactive) return;
        self->pack()->detachLater(true);
        self->ready_ = false;
    }

    void signal(float value) const {
        if (const int32_t to = data().thrustSignal; to >= 0 && to <= 3) pack()->setSignal(to + 1, value);
    }

    void fly();
    void lean(float drive, const Wishes& wish);

    bool ready_ = false, flies_ = false, broken_ = false;  // +1c, +1d, +1e
    float left_ = 0;                                       // +20: seconds
    world::Weak<world::Pack> car_;                         // +24
};

// PS2 0x2dfb40, HD 0x165df8. It seeks a speed, a bank and a way to turn. What drives it also carries it
void FlightController::fly() {
    world::Pack* const car = pack()->holder();
    if (!car) {
        ready_ = false;
        return land();
    }
    Car* const wheels = carOf(*car);
    if (!wheels) return;
    using Control = physics::CarControl;
    wheels->takeOver(0.125f, 2, Control::kStiff | Control::kDisableStickiness | Control::kSilent | Control::kHolds);

    const bool glider = slot == 0;  // the wings are no weapon
    physics::Frame& root = *car->root().body;
    const physics::Q4 turn = root.pose.turn;
    const physics::Motion now = root.speed;
    Wishes wish = wishesOf(*car);
    if (wish.computer) {
        wish.thrust = std::clamp(wish.thrust * 4, 0.5f, 1.0f), wish.reverse = 0;
        if (dot(now.linear, axisX(turn)) < 0) wish.turn = -wish.turn, wish.pitch = -wish.pitch;
    }
    constexpr float kRates[] = {0.5f, 1, 1};  // PS2 0x33fc38, by difficulty
    const float rate = kRates[static_cast<size_t>(world.difficulty)];
    physics::Q4 to = turn;
    if (wish.computer || world.difficulty == match::Difficulty::ToonTraining) {
        physics::swingUp(to, {0, 0, 1});
    } else if (const float part = (1 - std::abs(wish.pitch)) * 0.75f; part > 0) {
        const V3 up = rotateBack(turn, {0, 0, 1});
        const float roll = static_cast<float>(physics::arcTangent(-static_cast<double>(up.y), up.z));
        turnAbout(to, 0, part * (roll - wish.turn * (glider ? 1.5f : 1.0f) * rate));
    }
    const float drive = std::min(wish.thrust + wish.reverse, 1.0f), ahead = wish.thrust - wish.reverse;
    const V3 own = rotateBack(turn, now.linear);
    const V3 wanted{ahead * (glider ? 48.0f : 64.0f), 0, world.beat.pulse() ? -2.0 : 1.0};
    const V3 force = rotate(turn, {drive * 1.5 * (wanted.x - own.x), drive * 6 * (wanted.y - own.y), drive * 6 * (wanted.z - own.z)}) - world.gravity() * static_cast<double>(drive);
    V3 turning = rotate(to, {0, -wish.pitch * rate * (glider ? 4.0f : 3.0f), 0});
    turning.z += wish.turn * rate * (glider ? 2.5f : 3.0f);
    const auto gains = physics::springGains(2.5, 1.5, {physics::kStepSeconds, physics::kStepRate});
    const V3 torque = physics::axisAngle(turnOver(turn, to)) * gains.way - (now.angular - turning) * gains.speed;
    const auto& body = physics::wholeBody(root);
    world.space->push(root, {force * body.bundledMass, torque * body.bundledInertia});

    if (glider) smokeFromWings(*pack(), drive > 0.125f);
    else lean(ahead, wish);
    signal(drive);
    setCanFly(car, true);
    if (auto* view = world.cameraOf(car)) view->shock(0.25f);
    left_ -= static_cast<float>(Mixture(drive).of(data().burns)) * world.stepLength();
    if (left_ <= 0) empty();
}

// The rocket bends to where it pushes; backwards it turns round
void FlightController::lean(float drive, const Wishes& wish) {
    const physics::Q4 way = physics::along({drive < 0 ? -1.0 : 1.0, wish.turn * 0.25f, wish.pitch * 0.25f});
    physics::SoftBody& soft = world.space->softBodies().force(*frame->body);
    physics::SoftPoints by = soft.rest(soft.form());
    for (V3& p : by.at) p = rotate(way, p) - p;
    soft.push(by, f32(soft.spring.way / (world.space->softBodies().time.rate - soft.spring.speed)));
}

void FlightController::step() {
    if (later()) {
        if (ready_ && !broken_) fly();
        return;
    }
    if (!ready_ || !flies_ || broken_) return;
    if (!pack()->holder()) return land();
    if (left_ <= 0 || !car_) return;
    const Shared& s = data();
    world::Pack& car = *car_;
    setCanFly(&car, true);
    const float leans = anglesOf(axesOf(worldPlace().turn)).x.value();
    const physics::FrameData& body = physics::wholeBody(*car.root().body);
    const f32 mass = body.bundledMass, inertia = body.bundledInertia;
    Wishes wish = wishesOf(car);
    if (wish.computer) {
        const V3 ahead = axisX(car.root().place().turn), speed = car.root().speed().linear;
        if (speed.x * ahead.x + speed.y * ahead.y + speed.z * ahead.z < 0) wish.turn = -wish.turn;
    }
    if (wish.triggers[1] && !s.triggered.empty()) world.send(static_cast<Shared&>(*shared).triggered, this, frame.get(), nullptr);
    if (s.invertsPitch != wish.computer) wish.pitch = -wish.pitch;
    signal(f32(static_cast<double>(wish.thrust) - wish.reverse).value());

    const Mixture mix(wish.thrust);
    V3 thrust{mix.of(s.thrusts), 0, 0}, turning;
    const f32 slow = mix.of(s.slows), slowTurning = mix.of(s.slowsTurning);
    // Its wheels on the ground only let it lift its nose
    Car* const wheels = carOf(car);
    const V3 ground = wheels ? wheels->ground() : V3{};
    const bool onGround = ground.z * ground.z + ground.y * ground.y + ground.x * ground.x != 0;  // 0x19f7d0
    using Control = physics::CarControl;
    if (!onGround) {
        if (wheels)  // 0xe7ee0
            wheels->takeOver(0.1f, 2, Control::kNoMarks | Control::kDisableFlightStabilizer | Control::kDisableStickiness | Control::kDisableDriving | Control::kHolds);
        const double back = mix.of(s.stabilizes, -static_cast<double>(leans));
        double roll = 0;
        if (static_cast<double>(s.mostRoll) * kDegree > leans) {
            const double turn = -static_cast<double>(wish.turn);
            roll = mix.of(f32(turn * s.rolls.x), f32(turn * s.rolls.y), turn * s.rolls.z) + s.trim.x;
        }
        turning = {roll + back, mix.of(s.pitches, wish.pitch) + s.trim.y, mix.of(s.yaws, wish.turn) + s.trim.z};
        dampen(*world.space, *car.root().body, {slow, slow, slow}, {slowTurning, slowTurning, slowTurning});
    } else {
        if (wheels) wheels->takeOver(0.1f, 2, 0);  // 0xe7f60
        if (thrust.x != 0) turning.y = mix.of(s.pitches, wish.pitch);
        dampen(*world.space, *car.root().body, {slow, slow, slow}, {0, slowTurning, 0});
    }

    thrust = thrust * static_cast<double>(mass);
    turning = turning * static_cast<double>(inertia);
    const physics::Q4 turn = worldPlace().turn;
    thrust = rotate(turn, thrust);
    if (s.level) {
        physics::Q4 straight = turn;
        turnAbout(straight, 0, -leans);
        turning = rotate(turn, {turning.x, 0, 0}) + rotate(straight, {0, turning.y, turning.z});
    } else {
        turning = rotate(turn, turning);
    }
    world.space->push(*car.root().body, {thrust, turning});
    world.shakePad(pack()->rootPack(), f32(mix.of(s.rumblesRight)).value(), f32(mix.of(s.rumblesLeft)).value(), world.stepLength(), 7);
    const double left = left_ - mix.of(s.burns, world.stepLength());
    left_ = static_cast<float>(left);
    if (left <= 0) empty();
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_FlightController, rerun::funcs::FlightShared, rerun::funcs::FlightController);
}
