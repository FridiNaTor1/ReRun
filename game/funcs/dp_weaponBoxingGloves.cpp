// The boxing gloves: two fists on bending arms, that strike in turn towards whom the driver has chosen
#include <algorithm>
#include <cmath>
#include <vector>

#include "funcs/car.h"
#include "funcs/flatten.h"
#include "funcs/match_parts.h"
#include "funcs/pull.h"
#include "funcs/weapon.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::SoftBody;
using physics::SoftForm;
using physics::SoftPoints;
using physics::V3;

constexpr float kHalf = 1.09f;     // 0x27c9c4: from the middle of a glove to its wrist
constexpr float kReach = 6;        // 0x27c9b8
constexpr float kFrequency = 8;    // 0x27c9c0
constexpr float kGuard = 0.5f;     // 0x27c9c8: how far in front they are held
constexpr double kMostMass = 4096;  // 0x27c9b0
constexpr float kThrown = 7;        // 0x27c9b4
constexpr V3 kUpwards{0, 0, 1};     // 0x2c9d90

struct GlovesShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    int uses = 10;                                              // +60
    float push = 32;                                            // +64
    std::string smack;                                          // +68
    world::Ref<world::Object> swings, hitsCar, hits, misses;    // +70, +78, +80, +88: nothing plays the last
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1MaxUses", uses), f("m1Impulse", push), f("m1_SmackFx", smack), f("m1_SoundHitSwing", swings), f("m1_SoundHitCar", hitsCar);
        f("m1_SoundHitWorld", hits), f("m1_SoundMissed", misses);
        stepList = 2, contactOrder = 3;  // 0xa60f1
    }
};

class BoxingGloves final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    int capacity() const { return world.setup.rules.overdrive() ? 24 : data().uses; }  // HD 0x5f650, overrides the pack's 15
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(capacity())}; }
    int killLine() override { return 0xff; }                                                                           // 0xa6020

    void packActive(bool active) override {  // 0xa6990
        if (!active) struck_.clear();
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xa6a80
        if (message.kind == world::MessageKind::SetSwitch) {
            if (static_cast<const world::SetSwitch&>(message).value != 1 || left_ < 1) return;
            struck_.clear();
            hand_ ^= 1;
            until_ = static_cast<float>(static_cast<double>(world.time()) + 0.125);
            hear(data().swings, worldPoint());
            return;
        }
        if (message.kind == world::MessageKind::Spawned) left_ = capacity();
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        meets(contact);
        return physics::Answer::Ignore;
    }

    void step() override;

    void drop() override {
        Weapon::drop();
        struck_.clear();
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(hand_), h.add(guards_), h.add(until_), h.add(left_), h.add(struck_);
    }

private:
    const GlovesShared& data() const { return static_cast<const GlovesShared&>(*shared); }
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
    }
    void meets(const physics::Contact& contact);
    void throwBack(world::Pack& whom, const physics::Contact& contact);

    uint8_t hand_ = 1;     // +1c: which one strikes: 0 the first frame, whose shape has type 4; 1 the second, type 5
    uint8_t guards_ = 0;   // +1d: that many ticks more it is held up against something close
    float until_ = 0;      // +20: it strikes
    int left_ = 1;         // +24: the original sets none until it is taken
    std::vector<world::Weak<world::Pack>> struck_;  // +28: by this stroke
};

void BoxingGloves::meets(const physics::Contact& contact) {
    if (contact.otherShape->byte(0x0f) & 0x11) return;
    world::Frame& other = *contact.other->owner;
    const world::Ref<world::Pack> whom = other.pack->rootPack();
    const V3 up = axisZ(pack()->root().place().turn);
    if (std::abs(up.z * contact.normal.z + contact.normal.y * up.y + up.x * contact.normal.x) >= 0.675f && contact.depth <= 0.75) {
        // What it stands on
        if (whom->root().body->pack->contactClass == 3 || whom->kind() == 1 || whom->kind() == 3) return;
    }
    if ((contact.shape->byte(0x0e) == 5) != (hand_ != 0) || until_ <= world.time()) {
        if (static_cast<double>(until_) + 0.25 < world.time() && contact.depth >= 0.25) guards_ = 0x20;
        return;
    }
    if (std::any_of(struck_.begin(), struck_.end(), [&](const auto& it) { return it.get() == whom.get(); })) return;
    struck_.emplace_back(whom.get());

    world::Pack& own = *holder();
    world::Frame& root = whom->root();
    if (whom->kind() == 6) {
        hear(data().hitsCar, contact.middle);
        if (!world.setup.rules.overdrive()) {
            if (auto* flags = dynamic_cast<world::FlagCarrier*>(whom->find("rh_flagHandler", false))) flags->loseFlag(nullptr, true);
            dent(*whom, own.root().place().position, 0.5f, &own, this, 3);
        }
        world.shakePad(whom.get(), 0.5f, 0.1f, 0.25f, 8);
        if (left_ > 0) left_--;
    } else {
        hear(data().hits, contact.middle);
    }
    world.shakePad(&own, 0.3f, 0, 0.25f, 5);
    const bool moves = !physics::isFixed(*root.body);
    if (world.setup.rules.overdrive()) {  // HD 0x5fc80
        if (whom->driven || whom->shared->brittle) {
            if (!impact(*whom, {0.32f, 2, &own, this, false, false, physics::Pose{contact.middle, physics::bringZ(contact.normal)}}, -contact.normal, 1, 0.25f)) return;
        }
        if (moves) pushAhead(*whom, contact.middle, -contact.normal, data().push, own.root());
        return;
    }
    // The nearest thing that can break
    world::Pack* hit = other.pack.get();
    while (hit && (!hit->shared->brittle || hit->kind() == 5)) hit = hit->holder();
    if (hit) hit->hurt(hit->root(), moves ? 0.1875f : 0.5f, pack()->rootPack(), this, contact.middle, contact.normal);
    else if (whom->kind() != 6) world.raise({4, pack()->rootPack(), &root, deliveryOf(contact), 0});
    if (moves) throwBack(*whom, contact);
}

void BoxingGloves::throwBack(world::Pack& whom, const physics::Contact& contact) {  // 0xa6e38
    const world::Frame &me = holder()->root(), &root = whom.root();
    const V3 ahead = axesOf(me.place().turn)[0];
    const V3 &a = me.speed().linear, &b = root.speed().linear;
    const double x = static_cast<double>(a.x) - b.x, y = static_cast<double>(a.y) - b.y, z = static_cast<double>(a.z) - b.z;
    const double fast = ahead.y * y + ahead.x * x + ahead.z * z + data().push;
    const V3 wanted{ahead.x * fast, ahead.y * fast, fast * ahead.z + 4.0};
    V3 arm = contact.middle - root.place().position;
    shortenArm(*root.body, arm);
    arm = arm * 0.625;
    double mass = 1.0 / yieldAt(*root.body, ahead, arm);
    if (kMostMass < mass) mass = kMostMass;
    mass *= physics::kStepRate;
    const V3 force = wanted * mass;
    shortenArm(*root.body, arm);
    world.space->push(*root.body, {force, cross(arm, force)});
    if (Car* car = carOf(whom)) car->takeOver(0.083333336f, 2, 0x0d);

    const world::Ref<world::Pack> made = world.makeBatch(data().smack);
    if (!made) return;
    // To a side, by chance, and up
    const bool left = static_cast<double>(world.random.next()) * 6.103702e-05f - 1.0 > 0;
    const V3 side = left ? cross(kUpwards, ahead) : cross(ahead, kUpwards);
    made->setPlace({contact.middle + kUpwards, worldPlace().turn});
    made->setSpeed({{side.x * kThrown, side.y * kThrown, side.z * kThrown + kThrown}, {}});
    made->activate();
}

void BoxingGloves::step() {  // 0xa6240
    world::Frame& root = pack()->root();
    physics::Q4 turn;
    if (const world::Pack* at = target()) {
        V3 way = pointBack(root.place(), at->middle());
        const double least = std::sqrt(way.y * way.y + way.z * way.z) * 1.5;
        if (way.x < least) way.x = least;
        turn = physics::along(way);
    }
    const bool strikes = world.time() < until_;
    if (strikes) {
        // The car leans into it
        if (SoftBody* car = world.space->softBodies().of(*holder()->root().body)) {
            const V3 ahead = axisX(turn);
            SoftPoints by{{0, SoftForm::Curved}, std::vector<V3>(7)};
            by.at[6] += ahead * 0.75;
            by.at[6].y = by.at[6].y + (hand_ ? -0.5 : 0.5);
            by.at[4u + hand_] += ahead * 0.375;
            by.at[5u - hand_] -= ahead * 0.375;
            car->push(by, f32(car->spring.way / (physics::kStepRate - car->spring.speed)));
        }
    }
    const auto& parts = root.body->children;
    for (size_t i = 0; i < 2; i++) {
        physics::Frame &glove = *parts[i], &arm = *parts[i + 2];
        physics::MovingJoint& joint = physics::jointOf(glove);
        physics::Q4 to = turn;
        double x, damping = 1;
        f32 y, z;
        if (strikes && hand_ == i) {
            const V3 ahead = axisX(to);
            const f32 far = ahead.x * kReach;
            x = far, y = ahead.y * kReach, z = ahead.z * kReach;
            damping = 0;
            SoftBody& body = world.space->softBodies().force(glove);
            if (body.priority <= 4) body.priority = 4, body.setSpring(8, 1);
            body.grow({3, 3, 3});
        } else {
            const f32 back = static_cast<double>(kGuard) - kHalf;
            const bool guards = guards_ && !strikes;
            if (guards) to = physics::along({0.125f, i ? -1.0f : 1.0f, 1});
            const V3 ahead = axisX(to);
            x = ahead.x * back, y = ahead.y * back, z = ahead.z * back;
            if (!guards) {  // they dance
                const uint32_t beat = world.ticks() >> 4;
                const f32 first = x;
                z = z + (beat & 1 ? 0 : 0.125);
                y = y + (beat & 2 ? -0.0625 : 0.0625);
                if ((beat - 2 * static_cast<uint32_t>(i)) & 2) x = first + 0.0625;
            }
        }
        const f32 from = x - kHalf;
        const V3 half = axisX(to);
        const f32 up = half.z * kHalf, ahead = half.x * kHalf + from;
        physics::JointMemory now;  // place, turn, speeds
        joint.remember(now);
        const V3 way{static_cast<double>(ahead) - now[0], half.y * kHalf + y - now[1], static_cast<double>(up) + z - now[2]};
        const V3 speed{now[7], now[8], now[9]}, turning{now[10], now[11], now[12]};
        const V3 linear = physics::springPull(way, speed, kFrequency, damping);
        const V3 angular = physics::springPull(axisAngle(turnOver({now[3], now[4], now[5], now[6]}, to)), turning, kFrequency, 1);
        const f32 own[6] = {linear.x, linear.y, linear.z, angular.x, angular.y, angular.z};
        joint.push(own, 4);

        // The arm's far end goes where the glove will be
        SoftBody& body = world.space->softBodies().force(arm);
        if (body.priority <= 4) body.priority = 4, body.setForce({0, 0});
        const f32* gains = joint.accelerations();
        const double step = physics::kStepSeconds;
        const f32 fastX = step * gains[0] + speed.x, partZ = step * gains[2];
        const f32 goesX = fastX * step, goesY = (step * gains[1] + speed.y) * step;
        const V3 at{static_cast<double>(goesX) + now[0], static_cast<double>(goesY) + now[1], (static_cast<double>(partZ) + speed.z) * step + now[2]};
        SoftPoints points = body.rest({});
        points.at[2] += at, points.at[3] += at;
        body.setPoints(points);
    }
    if (guards_) guards_ = static_cast<uint8_t>(std::max(0, guards_ - 120 / static_cast<int>(world::World::kStepsPerSecond)));
    if (left_ < 1) pack()->detachLater(true);
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponBoxingGloves, rerun::funcs::GlovesShared, rerun::funcs::BoxingGloves);
}
