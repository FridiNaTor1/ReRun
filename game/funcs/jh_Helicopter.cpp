// The gunship: rotor blades on the roof of a car, which flies as long as they turn and cuts in two what they touch
#include "funcs/car.h"
#include "funcs/arena.h"
#include "funcs/flight.h"
#include "funcs/moves.h"
#include "funcs/points.h"
#include "funcs/slice.h"
#include "funcs/weapon.h"
#include "funcs/wound.h"
#include "funcs/wishes.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct HelicopterShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    float seconds = 0;                                  // +60
    float forward = 0;                                  // +64: accelerations
    float down = 0, hover = 0, up = 0;                  // +68, +6c, +70
    float pitchRate = 0, yawRate = 0, rollRate = 0;     // +74, +78, +7c; the last one is never read
    bool invertsPitch = false;                          // +80
    float mostPitch = 0;                                // +84: degrees
    float stabilizes = 0;                               // +88
    V3 slows, slowsTurning;                             // +8c, +98
    int32_t bladeSensor = 0;                            // +a4
    std::string halves;                                 // +a8
    float cutSpeed = 0, cutTurning = 0, planeScale = 0;  // +b0, +b4, +b8: never read
    int32_t score = 0;                                  // +bc
    float startUp = 0;                                  // +c0: seconds
    int32_t turnSignal = 0;                             // +c4
    float turnSpeed = 0;                                // +c8
    int32_t bendSignal = 0;                             // +cc
    float mostBend = 0;                                 // +d0
    float bob = 0, bobPeriod = 0;                       // +d4, +d8
    float sizeTime = 0;                                 // +dc
    std::array<world::Scalar, 2> rumble;                // +e0
    world::MessageList cut;                             // +e8: never read
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_startAmmo", seconds), f("m1_maxForwardThrust", forward), f("m1_minUpThrust", down), f("m1_medUpThrust", hover), f("m1_maxUpThrust", up);
        f("m1_pitchRate", pitchRate), f("m1_yawRate", yawRate), f("m1_rollRate", rollRate), f("m1_invertPitch", invertsPitch), f("m1_maxPitch", mostPitch);
        f("m1_stabilizeSpeed", stabilizes), f("m1_linDamping", slows), f("m1_angDamping", slowsTurning), f("m1_sliceCrepId", bladeSensor), f("m1_slicePid", halves);
        f("m1_sliceVLin", cutSpeed), f("m1_sliceVAng", cutTurning), f("m1_planeDScalar", planeScale), f("m1_killScoreId", score), f("m1_bladeStartupTime", startUp);
        f("m1_bladeRotateSignalId", turnSignal), f("m1_bladeRotateSpeed", turnSpeed), f("m1_bladeBendSignalId", bendSignal), f("m1_bladeBendMax", mostBend);
        f("m1_bobThrust", bob), f("m1_bobPeriod", bobPeriod), f("m1_sizeTime", sizeTime), f("m1_flightRumble", rumble), f("m1_sliceMsgs", cut);
        if (world.setup.rules.overdrive()) {
            seconds = 20;  // HD 0x1709f4
            nearest = 0, farthest = 64, shotSpeed = 150;
            aside = 0x1.ddb3d6p+1f, above = 0x1.bb67aep+0f, tolerance = 0x1.bdb3d4p+5f;
        }
    }
};

class Helicopter final : public Weapon, public world::FlightGear {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = value; }
    Ammo ammo() const override { return {Ammo::Time, left_, data().seconds}; }  // 0xe57a0

    void packActive(bool active) override {  // 0xe66d0
        if (active) {
            world.after(0, {&take, this, 0});
        } else {  // 0xe60a0
            ready_ = false;
            if (car_ && car_->active) setCanFly(car_.get(), false);
            world.forget(this, &gone);
            pack()->hidden = true;
        }
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe6590
        if (message.kind == world::MessageKind::Damage) {
            if (!ready_) return;
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!broken_ && (state == 3 || state == 4)) broken_ = true, setCanFly(car_.get(), false);  // 0xe64b0
            else if (broken_ && state == 0) broken_ = false, setCanFly(car_.get(), true);              // 0xe6520
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const Shared& s = data();
        if (!sensorHears(s.bladeSensor, c)) return physics::Answer::Go;
        if (!ready_ || broken_ || grown_ < 1) return physics::Answer::Ignore;
        const world::Delivery there = deliveryOf(c);
        world::Pack& hit = *there.from->pack;
        if (world.setup.rules.overdrive()) {  // HD 0x171604
            if ((world.ticks() & 31) || !car_) return physics::Answer::Ignore;
            world::Pack& root = *hit.rootPack();
            if (root.driven || root.shared->brittle || root.shared->cuttable)
                slash(root, {0x1.999998p-2f, 0, car_.get(), this}, c.middle, -c.normal, 32, &pack()->root(),
                      {&pack()->rootPack()->root(), axisZ(worldPlace().turn), s.halves, 0.5f});
            return physics::Answer::Ignore;
        }
        if (hit.shared->cuttable)  // 0xe58d0
            slice(hit, pack()->rootPack()->root(), axisZ(worldPlace().turn), s.halves, 0.5f, car_.get(), this, pointsFor(s.score));
        else if (hit.shared->brittle)
            hit.hurt(hit.root(), 1, car_.get(), this, there.place.position, c.normal);
        return physics::Answer::Ignore;
    }

    void step() override {  // 0xe62d0
        if (!ready_) return;
        const Shared& s = data();
        if (!broken_) {
            if (!car_) return;
            setCanFly(car_.get(), true);
            fly();
            if (grown_ < 1) grown_ = std::min(static_cast<float>(static_cast<double>(grown_) + growing_), 1.0f);
            signal(s.turnSignal, static_cast<float>(static_cast<double>(s.turnSpeed) * grown_));
            world.shakePad(pack()->rootPack(), world.number(s.rumble[0]), world.number(s.rumble[1]), 0, 4);
        } else {
            signal(s.turnSignal, 0);
        }
        signal(s.bendSignal, static_cast<float>((1.0 - grown_) * s.mostBend));
    }

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(ready_), h.add(broken_), h.add(car_), h.add(left_), h.add(grown_);
    }

private:
    using Shared = HelicopterShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    static void take(world::World& world, Object* object, int) {  // 0xe5ee0
        auto* self = static_cast<Helicopter*>(object);
        if (self->packInactive) return;
        const physics::Frame* on = self->pack()->root().body->parent;
        if (!on) return;
        const Shared& s = self->data();
        self->ready_ = true, self->broken_ = false;
        self->car_ = on->owner->pack.get();
        setCanFly(self->car_.get(), true);
        self->left_ = s.seconds;
        self->growOut(s.sizeTime);
        self->pack()->hidden = false;
        dropOtherWings(*self->car_, *self->pack());
        self->grown_ = 0;
        self->growing_ = static_cast<float>(static_cast<double>(world.stepLength()) * s.startUp);
        self->bobs_ = static_cast<float>(1.0 / s.bobPeriod);
    }

    void end() override { empty(); }
    void empty() {  // vtable +38, 0xe6160
        ready_ = false;
        if (car_ && car_->active) setCanFly(car_.get(), false);
        shrink({0, 0, 0}, data().sizeTime);
        world.after(data().sizeTime, {&gone, this, 0});
    }
    static void gone(world::World&, Object* object, int) {  // 0xe57d0
        auto* self = static_cast<Helicopter*>(object);
        if (self->packInactive) return;
        self->pack()->detachLater(true);
        self->pack()->hidden = true;
    }

    void signal(int32_t to, float value) const {
        if (to >= 0 && to <= 3) pack()->setSignal(to + 1, value);
    }

    void fly();
    void hover(Wishes wish);

    bool ready_ = false, broken_ = false;  // +1c, +1d
    world::Weak<world::Pack> car_;         // +20
    float left_ = 0;                       // +24: seconds
    float grown_ = 0;                      // +30: how fast the blades turn, of 1
    float bobs_ = 0;                       // +34: in a second
    float growing_ = 0;                    // +38: in a step
};

// HD 0x171c04–0x171f28, PS2 0x2e5970. Seek a local speed and a bank angle. Lift cancels gravity.
void Helicopter::hover(Wishes wish) {
    world::Pack& car = *car_;
    physics::Frame& root = *car.root().body;
    if (wish.computer != data().invertsPitch) wish.pitch = -wish.pitch;
    if (wish.computer && dot(axisX(frame->place().turn), frame->speed().linear) < 0) wish.turn = -wish.turn;
    left_ -= world.stepLength();
    const float drive = wish.thrust - wish.reverse;
    V3 ahead = axisX(root.pose.turn);
    ahead.z = 0;
    physics::Q4 target = physics::along(ahead);
    if (Car* wheels = carOf(car)) {
        using Control = physics::CarControl;
        wheels->takeOver(0.1f, 2, Control::kStiff | Control::kDisableStickiness | Control::kSilent | Control::kHolds);
        if (dot(wheels->ground(), wheels->ground()) != 0) wish.pitch += 1;
    }
    // HD 0x171d34, PAL 0x2e5970. The pulse can already be in progress at pickup.
    const float lift = wish.pitch * 24 + (world.beat.pulse() ? -3 : 1.5f);
    const V3 now = rotateBack(target, root.speed.linear);
    const V3 thrust{(drive * 64 - now.x) * 1.25, -now.y * 3, (lift - now.z) * 3};
    const V3 force = rotate(target, thrust) - world.gravity();
    turnAbout(target, 1, drive * 0.3f);
    turnAbout(target, 0, wish.turn * -0.43f);
    const V3 change = physics::axisAngle(turnOver(root.pose.turn, target));
    const auto gains = physics::springGains(2, 1, {physics::kStepSeconds, physics::kStepRate});
    const V3 speed = root.speed.angular - V3{0, 0, wish.turn * 4};
    const V3 torque = change * gains.way - speed * gains.speed;
    const auto& body = physics::wholeBody(root);
    world.space->push(root, {force * body.bundledMass, torque * body.bundledInertia});
    if (left_ <= 0) empty();
}

void Helicopter::fly() {  // 0xe5960
    const Shared& s = data();
    world::Pack& car = *car_;
    Wishes wish = wishesOf(car);
    if (world.setup.rules.overdrive()) return hover(wish);
    if (s.invertsPitch) wish.pitch = -wish.pitch;
    const physics::Q4 turn = worldPlace().turn;
    if (wish.computer) {
        const V3 ahead = axisX(turn), &speed = frame->speed().linear;
        if (speed.x * ahead.x + speed.y * ahead.y + speed.z * ahead.z < 0) wish.turn = -wish.turn;
    }
    const f32 drive = static_cast<double>(wish.thrust) - wish.reverse;
    left_ = static_cast<float>(static_cast<double>(left_) - world.stepLength());
    const double hover = s.hover;
    f32 lift = hover;
    if (wish.pitch > 0) lift = (s.up - hover) * wish.pitch + hover;
    else if (wish.pitch < 0) lift = hover - (s.down - hover) * wish.pitch;

    // The way it looks, once without leaning to any side and once only without rolling
    const f32 pitch = anglesOf(axesOf(turn)).y;
    V3 left = axisY(turn);
    left.z = 0;
    normalize(left);
    const V3 up{0, 0, 1};
    const physics::Q4 upright = physics::bringZX(up, left), level = physics::bringXY(axisX(turn), up);

    V3 force{0, 0, lift}, torque;
    Car* const wheels = carOf(car);
    const V3 ground = wheels ? wheels->ground() : V3{};
    using Control = physics::CarControl;
    if (ground.z * ground.z + ground.y * ground.y + ground.x * ground.x != 0) {  // 0x19f7d0
        if (wheels) wheels->takeOver(0.1f, 2, Control::kSilent);  // 0xe5860
    } else {
        if (wheels)  // 0xe57f0
            wheels->takeOver(0.1f, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer | Control::kSilent | Control::kHolds);
        force.x = physics::sine(pitch) * s.forward;
        force.z = physics::sine(static_cast<double>(world.time()) * bobs_ * static_cast<double>(6.2831855f)) * s.bob + lift;
        if (s.mostPitch * static_cast<double>(0.017453292f) > std::abs(static_cast<double>(pitch))) torque.y = drive * s.pitchRate;
        torque.z = static_cast<double>(wish.turn) * s.yawRate;
        const V3 back = physics::axisAngle(physics::turnFromTo(turn, level)) * static_cast<double>(s.stabilizes);
        torque = {static_cast<double>(back.x) + torque.x, static_cast<double>(back.y) + torque.y, static_cast<double>(back.z) + torque.z};
        turnUp(*world.space, *car.root().body, up, s.stabilizes);
        dampen(*world.space, *car.root().body, s.slows, s.slowsTurning);
    }
    const physics::FrameData& body = physics::wholeBody(*car.root().body);
    force = rotate(upright, force * static_cast<double>(body.bundledMass)) * static_cast<double>(grown_);
    torque = rotate(turn, torque * static_cast<double>(body.bundledInertia)) * static_cast<double>(grown_);
    world.space->push(*car.root().body, {force, torque});
    if (left_ <= 0) empty();
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Helicopter, rerun::funcs::HelicopterShared, rerun::funcs::Helicopter);
}
