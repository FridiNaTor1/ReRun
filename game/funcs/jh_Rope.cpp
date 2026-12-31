// The vines of the jungle: a car that jumps at one takes hold of it with an arm, swings on it, and gets a push when it lets go. The vine is one
// bent frame between its root and the frame at its far end; a third frame between them is where the car holds it, and two rods pull them together.
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/arm.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/mount.h"
#include "funcs/moves.h"
#include "funcs/rod.h"
#include "funcs/weapon.h"
#include "funcs/wishes.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;
using world::Pack;

struct RopeShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t topRod = 0, bottomRod = 0;  // +34, +38: 0 to 3
    V3 hand;                            // +3c: in the car
    float above = 0;                    // +48
    float aside = 0;                    // +4c: how far from its straight line a car takes hold
    float lowest = 0, highest = 0;      // +50, +54: along it
    bool alone = false;                 // +58: who holds this one gets no other
    bool letsGoForOther = false;        // +59
    bool letsGoForNext = false;         // +5a
    bool onContact = false;             // +5b
    float freeFor = 0;                  // +5c: seconds before the same car may take hold again
    bool sways = false;                 // +60
    float swayForce = 0, swayTurn = 0;  // +64, +6c. `m1_swayLin` (+68) is never asked for
    float push = 0;                     // +70: speed when it lets go
    float gravity = 0;                  // +74: more of it for the car
    float thrust = 0, turn = 0;         // +78, +7c
    V3 dampLinear, dampAngular;         // +80, +8c
    float upright = 0;                  // +98
    float leastThrust = 0;              // +9c
    float thrustAngle = 0;              // +a0
    bool arms = false;                  // +a4
    std::string arm;                    // +a8
    bool dropsComputer = false;         // +b0
    float computerAfter = 0;            // +b4
    bool notFlying = false;             // +b8
    mutable world::MessageList whenTaken, whenFree;  // +bc, +c4

    void load(world::Fields& f) override {
        float unused = 0;
        f("m1_swayLin", unused);  // nothing reads it
        f("m1_topSpringId", topRod), f("m1_bottomSpringId", bottomRod), f("m1_attachLc", hand), f("m1_attachZOffset", above);
        f("m1_maxAttachDistanceXY", aside), f("m1_minAttachDistanceZ", lowest), f("m1_maxAttachDistanceZ", highest);
        f("m1_denyMultiAttach", alone), f("m1_releaseOnMultiAttach", letsGoForOther), f("m1_releaseOnNewAttach", letsGoForNext);
        f("m1_attachOnContact", onContact), f("m1_disableCollisionTime", freeFor);
        f("m1_sway", sways), f("m1_swayForce", swayForce), f("m1_swayAng", swayTurn);
        f("m1_throwBoostFactor", push), f("m1_gravityScale", gravity), f("m1_carThrustSpeed", thrust), f("m1_carTurnSpeed", turn);
        f("m1_carDampLin", dampLinear), f("m1_carDampAng", dampAngular), f("m1_carStabilizeFactor", upright);
        f("m1_minThrustAngleFactor", leastThrust), f("m1_maxThrustAngle", thrustAngle), f("m1_doArmAttach", arms), f("m1_armPid", arm);
        f("m1_detachAis", dropsComputer), f("m1_detachAiDelay", computerAfter), f("m1_ignoreCanFly", notFlying);
        f("m1_attachMsgs", whenTaken), f("m1_releaseMsgs", whenFree);
    }
};

int signalOf(int32_t rod) { return rod >= 0 && rod <= 3 ? rod + 1 : 0; }                               // 0x570a0
uint8_t slotOf(int32_t rod) { return rod >= 0 && rod <= 3 ? static_cast<uint8_t>(rod + 9) : uint8_t{0}; }  // 0xf9420

struct Rope;
struct Ropes final : world::Note {  // 0x29e804: all that hang there, the first to come first
    std::vector<world::Weak<Rope>> all;
    void state(world::StateHash& h) const override;
};

struct Rope final : world::Func {
    using Func::Func;

    world::MessageList whenTaken, whenFree;  // +14, +1c

    void load(world::Fields& f) override { f("m0_attachMsgs", whenTaken), f("m0_releaseMsgs", whenFree); }
    void runs(bool on) override {
        if (!on) end();
    }
    void drop() override {
        end();
        held_ = {}, arm_ = {}, freed_.clear();
        Func::drop();
    }
    void receive(const world::Message& message, const world::Delivery& delivery) override {
        if (message.kind == world::MessageKind::Spawned) world.after(0, {[](world::World&, Object* self, int) { static_cast<Rope*>(self)->begin(); }, this, 0});
        Func::receive(message, delivery);
    }

    void step() override {  // 0xfb310
        if (!ready_) return;
        const RopeShared& s = data();
        if (!holds_) {
            if (s.sways) sway();
            bend();
            if (!s.onContact) return;
        } else {
            if (held_ && held_->gone()) held_ = {};
            if (!held_ || !held_->active) {
                release();
                return;
            }
            pull();
            if (carOf(*held_)) drive();
            if (!s.onContact || !s.letsGoForNext) return;
        }
        const std::vector<world::Ref<Pack>> packs = world.active;
        for (const world::Ref<Pack>& pack : packs)
            if (pack->kind() == 6 && pack->active && pack.get() != held_.get()) look(*pack);
    }

    void drawn() override {  // 0xf9600
        if (!ready_) return;
        bend();
        if (held_ && held_->gone()) held_ = {};
        if (!held_ || !held_->active || !arm_ || !arm_->acts()) return;
        // The hand turned as the car is, but with the vine where the vine bends
        const world::Frame& root = pack()->root();
        const V3 &place = hold_->place().position;
        const physics::Q4& turn = held_->root().place().turn;
        const V3 there = physics::softPointBack(*root.body, place);
        const auto way = [&](const V3& axis) {
            const V3 to = physics::softPoint(*root.body, there + physics::rotateBack(root.place().turn, axis));
            return to - physics::softPoint(*root.body, there);
        };
        V3 ahead = way(physics::axisX(turn)), up = way(physics::axisZ(turn));
        physics::normalize(ahead), physics::normalize(up);
        arm_->target = {place, physics::bringZThenX(up, ahead)};
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(holds_), h.add(hold_), h.add(far_), h.add(top_), h.add(bottom_), h.add(held_), h.add(arm_);
        h.add(holdRest_), h.add(farRest_), h.add(length_), h.add(part_), h.add(swayStart_);
        for (const Freed& one : freed_) h.add(one.pack), h.add(one.until);
    }

private:
    struct Freed {
        world::Weak<Pack> pack;
        float until;
    };
    const RopeShared& data() const { return static_cast<const RopeShared&>(*shared); }

    static Rod& rod(const world::Weak<Func>& func) { return dynamic_cast<Rod&>(*func); }

    void begin() {  // 0xfa4a0
        if (packInactive) return;
        const RopeShared& s = data();
        ready_ = true, holds_ = false;
        swayStart_ = aside(world.random) * world.time();
        top_ = pack()->inSlot(slotOf(s.topRod)), bottom_ = pack()->inSlot(slotOf(s.bottomRod));
        if (!dynamic_cast<Rod*>(top_.get()) || !dynamic_cast<Rod*>(bottom_.get()) || frame->body->children.size() < 2) throw std::runtime_error("a rope without its rods: " + pack()->shared->name());
        hold_ = bottom_->frame;
        const std::vector<physics::Frame*>& below = frame->body->children;
        far_ = below[below[0] == hold_->body ? 1 : 0]->owner;
        holdRest_ = physics::pointBack(frame->place(), hold_->place().position);
        farRest_ = physics::pointBack(frame->place(), far_->place().position);
        rod(top_).holdOn(*hold_, hold_->place().position);
        rod(bottom_).holdOn(*far_, far_->place().position);
        const V3 &p = pack()->root().place().position, &q = far_->place().position;
        const f32 x = static_cast<double>(q.x) - p.x, y = static_cast<double>(q.y) - p.y, z = static_cast<double>(q.z) - p.z;
        length_ = std::sqrt(z * z + y * y + x * x);
        rest();
        world.notes.get<Ropes>().all.push_back(this);
    }

    void end() {  // 0xfa1d0
        ready_ = false;
        if (world.notes.find<Ropes>()) std::erase_if(world.notes.get<Ropes>().all, [this](const world::Weak<Rope>& one) { return one.get() == this; });
    }

    void rest() {  // both halves the same
        part_ = 0.5;
        const f32 half = length_ * 0.5;
        pack()->setSignal(signalOf(data().topRod), half.value());
        pack()->setSignal(signalOf(data().bottomRod), half.value());
    }

    void sway() {  // 0xf8bd0
        physics::Frame& body = *hold_->body;
        const double angle = (static_cast<double>(world.time()) + swayStart_) * data().swayTurn;
        const double by = static_cast<double>(data().swayForce) * physics::wholeBody(body).bundledMass;
        const f32 x = physics::cosine(angle), y = physics::sine(angle);
        world.space->push(body, {{x * by, y * by, 0}, {}});
        physics::wakeUp(body);
    }

    // The soft body goes through its root, the frame that a car holds and the one at its far end: 1, u and u² of the way along it. 0xf8c80
    void bend() {
        physics::SoftBody* body = world.space->softBodies().bend(*pack()->root().body);
        if (!body) return;
        const physics::Pose& at = frame->place();
        const V3 start = physics::pointBack(at, at.position), hold = physics::pointBack(at, hold_->place().position);
        const V3 far = physics::pointBack(at, far_->place().position);
        const f32 square = part_ * part_;
        const double by = part_ * 4.0 - square * 4.0;
        const f32 stored = by;
        V3 bow = -holdRest_;
        for (int i = 0; i < 3 && by != 0; i++) {
            const double twice = static_cast<double>(square) + square;
            const double left = (hold[i] - (twice - part_ * 3.0 + 1.0) * start[i]) - (twice - part_) * far[i];
            bow[i] = (i < 2 ? static_cast<double>(f32(left / by)) : left / stored) - holdRest_[i];
        }
        const V3 down = far - farRest_;
        physics::SoftPoints points = body->rest({0, physics::SoftForm::Curved});
        for (size_t i = 0; i < 3; i++) points.at[i] = points.at[i] + down;
        points.at[3] = points.at[3] + bow;
        for (size_t i = 4; i < points.at.size(); i++) points.at[i] = {};  // the original writes no more of them
        body->setPoints(points);
    }

    bool mayHold(const Pack& car) {  // 0xfa7d0
        for (size_t i = freed_.size(); i-- > 0;) {
            if (freed_[i].until <= world.time()) freed_.erase(freed_.begin() + static_cast<ptrdiff_t>(i));
            else if (freed_[i].pack.get() == &car) return false;
        }
        return true;
    }

    void look(Pack& car) {  // whether it is near enough
        const RopeShared& s = data();
        if (s.notFlying)
            if (const auto* flies = car.notes.find<world::CanFly>(); flies && flies->on) return;
        if (!mayHold(car)) return;
        const V3 place = car.root().place().position;
        const auto near = [&](const world::Frame& to) {
            const V3& p = to.place().position;
            const double x = static_cast<double>(p.x) - place.x, y = static_cast<double>(p.y) - place.y, z = static_cast<double>(p.z) - place.z;
            return std::sqrt(x * x + z * z + y * y) <= length_;
        };
        if (!near(*frame) || !near(*far_) || !near(*hold_)) return;
        const V3 there = physics::softPointBack(*frame->body, place);
        if (static_cast<double>(there.y) * there.y + static_cast<double>(there.z) * there.z > static_cast<double>(s.aside) * s.aside) return;
        take(car, physics::point(car.root().place(), s.hand));
    }

    void take(Pack& car, const V3& hand) {  // 0xf9ad0
        const RopeShared& s = data();
        if (held_) {
            if (!s.letsGoForNext) return;
            release();
        }
        const std::vector<world::Weak<Rope>>& all = world.notes.get<Ropes>().all;
        for (size_t i = 0; i < all.size(); i++) {
            Rope& other = *all[i];
            if (!other.holds_ || other.held_.get() != &car) continue;
            if (s.alone || other.data().alone) return;
            if (other.data().letsGoForOther) other.release();
        }
        f32 along = -static_cast<double>(physics::softPointBack(*pack()->root().body, hand).x) + s.above;
        if (along >= s.highest) along = s.highest;
        if (along <= s.lowest) along = s.lowest;
        part_ = along / length_;
        pack()->setSignal(signalOf(s.topRod), along.value());
        pack()->setSignal(signalOf(s.bottomRod), f32(length_ - along).value());
        rod(top_).holdOn(car.root(), car.root().place().position);
        held_ = &car;
        holds_ = true;
        tell(s.whenTaken), tell(whenTaken);
        if (car.kind() != 6) return;
        if (s.dropsComputer && wishesOf(car).computer)
            world.after(s.computerAfter, {[](world::World&, Object* self, int) { static_cast<Rope*>(self)->release(); }, this, 0});  // 0xf86e0
        if (s.arms) reach(car, hand);
    }

    void tell(world::MessageList& list) {
        const world::Frame& root = held_->root();
        const world::Delivery there{root.place(), root.speed()};
        world.send(list, this, &pack()->rootPack()->root(), &there);  // 0x1a5440: from the frame that all of it hangs on
    }

    void reach(Pack& car, const V3& hand) {  // an arm, at the mount for the side on which the vine is
        const physics::Pose& at = car.root().place();
        const V3 way = hand - at.position, left = physics::axisY(at.turn);
        const uint8_t side = left.z * way.z + left.y * way.y + left.x * way.x >= 0 ? 5 : 6;
        for (const world::Ref<Func>& func : car.funcs) {
            auto* mount = dynamic_cast<Mount*>(func.get());
            if (!mount || mount->data().hold || mount->data().place != side) continue;
            const world::Ref<Pack> arm = throwBatch(world, data().arm, at, {});
            if (!arm) return;
            mount->hang(*arm);
            arm_ = dynamic_cast<Arm*>(arm->find("jh_Arm", false));  // which side it is (its +18) it finds out itself when it begins, 0x10b1cd
            return;
        }
    }

    void release() {  // 0xfabe0
        if (packInactive || !holds_) return;
        const RopeShared& s = data();
        const world::Ref<Pack> car = held_.get();
        freed_.push_back({car.get(), f32(static_cast<double>(world.time()) + s.freeFor).value()});
        rest();
        rod(top_).holdOn(*hold_, hold_->place().position);
        holds_ = false;
        if (arm_ && arm_->acts()) arm_->pack()->detachLater(true);
        arm_ = {};
        if (held_) tell(s.whenFree), tell(whenFree);
        held_ = {};
    }

    void pull() {  // 0xf9860: where the car's hand is, there is the vine
        const V3 hand = physics::point(held_->root().place(), data().hand);
        physics::Frame& body = *hold_->body;
        physics::MovingJoint& joint = physics::jointOf(body);
        const V3 way = physics::pointBack(body.parent->pose, hand) - holdRest_;
        physics::JointMemory m{};
        joint.remember(m);
        m[0] = way.x, m[1] = way.y, m[2] = way.z;
        joint.recall(m);
        body.pose.position = hand;
        joint.steer(std::array<f32, 6>{}.data(), 9);
    }

    void drive() {  // 0xf91b0
        const RopeShared& s = data();
        using Control = physics::CarControl;
        carOf(*held_)->takeOver(0.1f, 2, Control::kDisableDriving | Control::kDisableStickiness | Control::kDisableFlightStabilizer | Control::kHolds);
        physics::Frame& body = *held_->root().body;
        dampen(*world.space, body, s.dampLinear, s.dampAngular);
        turnUp(*world.space, body, {0, 0, 1}, s.upright);
        const V3 pull = world.gravity();
        const f32 mass = physics::wholeBody(body).bundledMass, y = pull.y * s.gravity, z = pull.z * s.gravity;
        world.space->push(body, {{static_cast<double>(pull.x) * s.gravity * mass, y * mass, z * mass}, {}});
        steer();
    }

    void steer() {  // 0xf88f0
        const RopeShared& s = data();
        const Wishes wishes = wishesOf(*held_);
        physics::Frame& body = *held_->root().body;
        f32 drive = wishes.thrust != 0 ? wishes.thrust : wishes.pitch;
        V3 way = physics::axisX(body.pose.turn);
        if (wishes.reverse != 0) drive = -1;
        if (drive < 0) way = {-way.x, -way.y, -way.z};
        // The less it moves that way already, the less it is driven
        V3 speed = body.speed.linear;
        physics::normalize(speed);
        f32 straight = speed.y * way.y + speed.z * way.z + way.x * speed.x;
        straight = straight >= 1.0 ? 1.0 : straight <= 0.0 ? 0.0 : straight.value();
        f32 off = physics::arcTangent(std::sqrt((straight + 1.0) * (1.0 - straight)), straight) * f32(1.0 / s.thrustAngle);
        off = off >= 1.0 ? 1.0 : off <= 0.0 ? 0.0 : off.value();

        const physics::FrameData& whole = physics::wholeBody(body);
        const f32 thrust = ((s.leastThrust + 1.0) - off) * drive * s.thrust, turn = static_cast<double>(wishes.turn) * s.turn;
        // Both as if they were places in the car: where it is in the arena comes on top, in the original too
        world.space->push(body, {physics::point(body.pose, {thrust * whole.bundledMass, 0, 0}), physics::point(body.pose, {0, 0, turn * whole.bundledInertia})});
        if (!wishes.triggers[0]) return;
        const V3 away = physics::axisX(body.pose.turn);
        body.joint->steer(std::array<f32, 6>{away.x * s.push, away.y * s.push, away.z * s.push}.data(), 5);
        release();
    }

    bool ready_ = false, holds_ = false;            // +24, +25
    world::Weak<world::Frame> hold_, far_;          // +2c, +30
    world::Weak<Func> top_, bottom_;                // +3c, +40
    V3 holdRest_, farRest_;                         // +44, +50: in the root
    world::Weak<Arm> arm_;                          // +5c
    f32 length_, part_;                             // +6c, +70: of it where the car holds it
    f32 swayStart_;                                 // +74
    world::Weak<Pack> held_;                        // +78
    std::vector<Freed> freed_;                      // +7c
};

void Ropes::state(world::StateHash& h) const {
    for (const world::Weak<Rope>& one : all) h.add(one);
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Rope, rerun::funcs::RopeShared, rerun::funcs::Rope);
}
