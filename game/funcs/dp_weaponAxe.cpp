// Axe and hammer: an arm of three hinges that swings down before the car. The axe cuts cars in two, the hammer makes them flat and throws them up
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "funcs/camera_shake.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/flatten.h"
#include "funcs/slice.h"
#include "funcs/sprite.h"
#include "funcs/weapon.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::SoftBody;
using physics::V3;

// Of each the axe's and the hammer's
constexpr float kBackFor[2] = {0.1f, 0.0666667f};       // 0x27ca28: seconds
constexpr float kDownAfter[2] = {0.2f, 0.16666667f};    // 0x27ca30
struct Bend {
    float shoulder, elbow, hand;  // angles
};
constexpr Bend kAtRest[2] = {{0, 0, 0}, {0.325f, -0.5f, 0.25f}};                  // 0x27ca38, 0x27ca50, 0x27ca68
constexpr Bend kBack[2] = {{0.5f, 1, -0.875f}, {0, 0.75f, -0.75f}};               // 0x27ca40, 0x27ca58, 0x27ca70
constexpr Bend kDown[2] = {{-2, 0.625f, -0.95f}, {-1.75f, 0.25f, -1}};            // 0x27ca48, 0x27ca60, 0x27ca78

constexpr float kAny = 6.103702e-05f;       // 0x27ae88: a random number times this is 0 to 2
constexpr float kAnyUp = 1.5259255e-05f;    // 0x27c970: 0 to 0.5

struct AxeShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    int swings = 4;                                                // +60
    std::string sparks, explodes, halves;                          // +64, +6c: nothing reads it; +74
    world::Ref<world::Object> misfires, hits, hitsCar, swoosh;     // +7c: nothing plays it; +84, +8c, +94
    world::MessageList whatItHits;                                 // +9c
    bool hammer = false;                                           // +a4
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m_l1MaxSwings", swings), f("m_l1PidSparks", sparks), f("m_l1PidExplode", explodes), f("m_l1SlicedCarPid", halves);
        f("m_l1SoundMissfire", misfires), f("m_l1SoundHitWorld", hits), f("m_l1SoundHitCar", hitsCar), f("m_l1SoundSwing", swoosh);
        f("m_l1DamageMessages", whatItHits), f("isHammer", hammer);
        stepList = 2, contactOrder = 1;  // 0xa8f68
    }
};

class Axe final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    int capacity() const { return world.setup.rules.overdrive() ? (data().hammer ? 7 : 8) : data().swings; }  // HD 0x5d824
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(capacity())}; }
    int killLine() override { return data().hammer ? 0xfc : 0xfd; }                                                    // 0xa71b0

    void runs(bool on) override {  // 0xa7230
        if (on) {
            pack()->standAside(true);
            left_ = capacity();
        }
        Weapon::runs(on);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xa87d0
        if (message.kind != world::MessageKind::SetSwitch) return Func::receive(message, delivery);
        if (static_cast<const world::SetSwitch&>(message).value != 1 || left_ < 1 || swings_) return;
        if (world.setup.rules.overdrive() && since_ + 0.5f >= world.time()) return;  // PS2 0x27b2f0
        swings_ = true;
        hit_ = hitCar_ = false;
        since_ = static_cast<float>(static_cast<double>(world.time()) - 0.0078125);
        struck_.clear();
        hear(data().swoosh, pack()->root().place().position);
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
        h.add(left_), h.add(hit_), h.add(hitCar_), h.add(swings_), h.add(since_);
        for (const auto& it : struck_) h.add(it);
    }

private:
    AxeShared& data() const { return static_cast<AxeShared&>(*shared); }
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        const auto* here = dynamic_cast<const world::Resource*>(sound.get());
        if (!here) return;
        world::Heard request{&here->data, at, {}};
        // The Xbox impact resources have unit volume. Use the HD one in Overdrive.
        if (world.setup.rules.overdrive() && pack()->shared->data.layout == pita::Layout::Xbox && sound.get() == data().hits.get()) request.part = 1.5f;
        world.hear(*this, request);
    }
    void meets(const physics::Contact& contact);
    void throwUp(world::Frame& whom);
    void ends();

    int left_ = 0;                  // +1c
    bool hit_ = false;              // +20: something, in this swing
    bool hitCar_ = false;           // +21
    bool swings_ = false;           // +22
    float since_ = 0;               // +24
    std::vector<world::Weak<world::Pack>> struck_;  // +28: in this swing
};

// 0xa7140
void bend(physics::Frame& frame, float angle, double frequency, double damping, f32 load = 0.0) {
    physics::MovingJoint& joint = physics::jointOf(frame);
    const physics::SpringGains gains = physics::springGains(frequency, damping, {physics::kStepSeconds, physics::kStepRate});
    const f32 push = (static_cast<double>(angle) - joint.angles()[0]) * gains.way - joint.speeds()[0] * gains.speed + load;
    joint.push(&push, 4);
}

void Axe::meets(const physics::Contact& contact) {
    if (contact.otherShape->byte(0x0f) & 1) return;
    world::Pack* hit = contact.other->owner->pack.get();
    const world::Ref<world::Pack> whom = hit->rootPack();
    if (std::any_of(struck_.begin(), struck_.end(), [&](const auto& it) { return it.get() == whom.get(); })) return;
    struck_.emplace_back(whom.get());
    world::Pack& own = *holder();
    world::Frame& me = own.root();
    if (world.setup.rules.overdrive()) {
        // HD 0x5d1c4, 0x5d234. The same swing may reach several cars. A driven hit costs one use when the swing ends.
        // One that meets anything else first ends there, with a star.
        if (whom->driven) hit_ = hitCar_ = true;
        const size_t kind = data().hammer;
        if (kind && (whom->driven || whom->shared->brittle)) {
            constexpr float amount = 0x1.999998p-2f;  // HD 0x5ce08, 0x3ecccccc
            const auto squash = [&] {
                const auto wreck = flattenWreck(*whom, own);
                if (!wreck) return false;
                throwUp(wreck->root());
                return true;
            };
            if (impact(*whom, {amount, 5, &own, this, false, false, physics::Pose{contact.middle, physics::bringZ(contact.normal)}}, -axisZ(me.place().turn), 1, 2, squash))
                pushAhead(*whom, contact.middle, -contact.normal, 16, me);
        } else if (whom->driven || whom->shared->brittle) {
            slash(*whom, {0.72f, 5, &own, this}, contact.middle, -contact.normal, 28, &me,
                  {&me, axisY(me.place().turn), data().halves, 0.75f});
        }
        if (hit_) return;
        hear(data().hits, contact.middle);
        joltCamera(own);
        world.shakePad(&own, 0.25f, 0.5f, 0.125f, 8);
        const physics::Pose at{contact.middle, physics::bringZ(contact.normal)};
        world.bursts.star(world, at, 1.5, 0x00ffff);  // HD 0x5d458, PS2 0x27b7a0: yellow
        if (kind) {
            std::array<V3, 6> speeds;
            for (V3& speed : speeds) {
                const f32 x = aside(world.random) * 10.0, y = aside(world.random) * 10.0, z = funcs::part(world.random) * 4.0 + 4.0;
                speed = rotate(at.turn, V3{x, y, z} + me.speed().linear);  // the original turns the car's speed too
            }
            if (const world::Ref<world::Pack> made = burst(world, data().sparks, at.position, inFlight(world, speeds))) made->setPlace(at);
        }
        since_ = world.time() - kDownAfter[kind] - 0.025f;
        return;
    }
    if (whom->kind() == 6 && pointBack(own.body->place, whom->root().place().position).x < 0) return;  // behind it

    const bool hammer = data().hammer;
    bool caught = false;
    for (;;) {
        if (hammer && !hit->holder()) {
            const bool flat = hit->kind() != 8 && !shielded(*hit) && flatten(*hit, {0, 0, -1}, 1, &own, this, 0xf);
            if (hit->kind() == 6 || flat) {
                world.shakePad(hit, 0.7f, 0.7f, 0.25f, 8);
                throwUp(hit->root());
                caught = true;
                break;
            }
        } else if (hit->shared->cuttable) {
            world.shakePad(hit, 0.8f, 0.8f, 0.25f, 8);
            slice(*hit, me, axisY(me.place().turn), data().halves, 0.75f, me.pack.get(), this, 0xf);
            caught = true;
            break;
        }
        world.shakePad(&own, 0.4f, 0.2f, 0.25f, 6);
        if (hit->shared->brittle) {
            hit->hurt(hit->root(), 1, &own, this, contact.middle, contact.normal);
            break;
        }
        if (world::Pack* on = hit->holder()) {
            hit = on;
            continue;
        }
        // Nothing of it breaks: it is pushed along, 8 faster than the car
        physics::Frame& body = *hit->root().body;
        if (physics::isFixed(body)) break;
        const V3 ahead = axisX(me.place().turn), &a = me.speed().linear, &b = body.speed.linear;
        const f32 wanted = a.z * ahead.z + a.y * ahead.y + ahead.x * a.x + 8.0;
        const double now = b.z * ahead.z + b.y * ahead.y + ahead.x * b.x;
        if (now < wanted) {
            const double force = (static_cast<double>(wanted) - f32(now)) * physics::wholeBody(body).bundledMass * physics::kStepRate;
            world.space->push(body, ahead * force, contact.middle);
        }
        break;
    }
    if (caught && hit->kind() == 6 && left_ && !hitCar_) hitCar_ = true, left_--;
    hit_ = true;
}

void Axe::throwUp(world::Frame& whom) {  // 0xa8933
    physics::Frame& body = *whom.body;
    const world::Frame& me = holder()->root();
    const V3 &own = me.speed().linear, &its = body.speed.linear;
    // The middle of both speeds, ahead no less than its own less 2, and up
    const f32 x = its.x + own.x, y = its.y + own.y;
    V3 to{x * 0.5, y * 0.5, (static_cast<double>(its.z) + own.z) * 0.5};
    const V3 ahead = axisX(me.place().turn);
    const f32 least = own.z * ahead.z + own.y * ahead.y + ahead.x * own.x - 2.0;
    const double goes = to.x * ahead.x + to.z * ahead.z + to.y * ahead.y;
    double up = to.z;
    if (goes < least) {
        const double more = static_cast<double>(least) - goes;
        const f32 left = ahead.y * more, rise = ahead.z * more;
        to.x = ahead.x * more + to.x;
        to.y = static_cast<double>(left) + to.y;
        up = static_cast<double>(to.z) + rise;
    }
    to.z = up + 5.0;
    const V3 side = axisY(me.place().turn);
    const V3 roll = side * 7.0;
    const V3 turning{-(side.x * 7.0), -static_cast<double>(roll.y), static_cast<double>(body.speed.angular.z) - roll.z};
    const physics::FrameData& weight = physics::wholeBody(body);
    const double mass = weight.bundledMass * physics::kStepRate, inertia = weight.bundledInertia * physics::kStepRate;
    const V3 &now = body.speed.linear, &turns = body.speed.angular;
    const f32 dy = static_cast<double>(to.y) - now.y, dz = static_cast<double>(to.z) - now.z;
    const f32 ty = static_cast<double>(turning.y) - turns.y, tz = static_cast<double>(turning.z) - turns.z;
    world.space->push(body, physics::Motion{{(static_cast<double>(to.x) - now.x) * mass, dy * mass, dz * mass},
                                            {(static_cast<double>(turning.x) - turns.x) * inertia, ty * inertia, tz * inertia}});
}

void Axe::step() {  // 0xa7270
    world::Pack& own = *holder();
    physics::Frame &head = *frame->body, &hand = *head.parent, &elbow = *hand.parent, &shoulder = *elbow.parent;
    const size_t kind = data().hammer;
    const auto bendAll = [&](const Bend& to, double frequency, double first, double then) {
        bend(shoulder, to.shoulder, frequency, first);
        bend(elbow, to.elbow, frequency, then);
        bend(hand, to.hand, frequency, then);
    };
    const bool later = world.setup.rules.overdrive();
    const float passed = world.time() - since_;
    const bool follow = later && hit_ && passed <= kDownAfter[kind] + 0.1f;
    if (!swings_ && !follow) {
        if (later) {  // PS2 0x27a740
            const bool returning = passed < kDownAfter[kind] + 0.5f;
            const auto rest = [&](physics::Frame& joint, double angle) {
                bend(joint, angle + physics::hingeLoad(joint) / 128, returning ? 4 : 6, returning ? 0.75 : 0.5);
            };
            rest(shoulder, kAtRest[kind].shoulder);
            rest(elbow, kAtRest[kind].elbow);
            rest(hand, kAtRest[kind].hand);
            return;
        }
        const double frequency = kind ? 2 : 3, damping = kind ? 0.875 : 0.675f;
        bend(shoulder, kAtRest[kind].shoulder, frequency, damping, physics::hingeLoad(shoulder));
        bend(elbow, kAtRest[kind].elbow, frequency, damping, physics::hingeLoad(elbow));
        bend(hand, kAtRest[kind].hand, frequency, damping, physics::hingeLoad(hand));
        return;
    }
    // The car leans back, then into it
    const auto lean = [&](size_t end, double frequency, double damping) {
        SoftBody& body = world.space->softBodies().force(*own.root().body);
        const f32 length = body.shape->half.x;
        std::array<V3, 3> by{};
        by[1].z = length * 0.375;
        by[end].z = length;
        if (body.priority <= 7) body.priority = 7, body.setSpring(3, 1);
        body.bendTo(by, frequency, damping);
    };
    // PS2 0x3516b8. The later head starts colliding one eighth of the way down.
    const float back = later && kind ? 1.0f / 15 : kBackFor[kind];
    const Bend down = later && kind ? Bend{-2, 0.25f, -1} : kDown[kind];
    const float contactAfter = back + (kDownAfter[kind] - back) * 0.125f;
    if (later ? swings_ && passed > contactAfter : passed >= 0) pack()->standAside(false);
    if (passed <= back) {
        bendAll(kBack[kind], 10, 0.75, 0.75);
        lean(2, 10, 0.5625);
    } else if (passed <= kDownAfter[kind]) {
        bendAll(down, 10, 0.25, 1);
        lean(0, 10, 0.1875);
    } else {
        if (swings_) {
            if (hit_ && !later) ends();
            pack()->standAside(true);
            swings_ = false;
            if (later && hitCar_ && left_) --left_;
            if (left_ < 1) return pack()->detachLater(true);
        }
        if (later) bendAll(down, 8, 4, 4);
        else {
            bendAll(down, 64, 2, 2);
            lean(0, 64, 2);
        }
    }
    SoftBody& body = world.space->softBodies().force(head);
    if (body.priority <= 4) body.priority = 4, body.setSpring(later ? 10 : swings_ ? 12 : 3, 1);
    const float size = kind ? 5 : 3;
    body.grow({size, size, size});
}

// A swing that has hit something: where the head came down there are sparks, and what is there hears of it
void Axe::ends() {
    const AxeShared& s = data();
    world::Pack& own = *holder();
    world::Frame& car = own.root();
    joltCamera(own);
    world.shakePad(&own, 0.25f, 0.5f, 0.125f, 8);
    V3 at = worldPoint();
    // As high above the ground as the car's lower side
    V3 up;
    if (const Car* it = carOf(*car.pack)) up = it->ground();
    if (up.x * up.x + up.y * up.y + up.z * up.z == 0) up = axisZ(car.place().turn);
    const V3& from = car.place().position;
    const auto shape = world.space->softBodies().shape(*car.body);  // +90, +9c
    const double lower = shape ? static_cast<double>(shape->centre.z) - shape->half.z : 0;
    const double x = static_cast<double>(from.x) - at.x, y = static_cast<double>(from.y) - at.y, z = static_cast<double>(from.z) - at.z;
    const f32 high = x * up.x + z * up.z + y * up.y + lower;
    const f32 aside = up.x * high;
    at = {static_cast<double>(aside) + at.x, up.y * high + at.y, up.z * high + at.z};

    V3 normal{0, 0, 1};
    physics::Ray ray;
    ray.from = {at.x, at.y, at.z + 1.0}, ray.along = {0, 0, -1}, ray.length = 4;
    ray.meets[2] = false;
    physics::RayHit ground;
    const bool found = world.space->ray(ray, ground);
    if (found) {
        normal = ground.normal;
        const f32 dy = normal.y * 0.25, dz = normal.z * 0.25;
        at = {normal.x * 0.25 + ground.point.x, static_cast<double>(dy) + ground.point.y, static_cast<double>(dz) + ground.point.z};
    }
    hear(hitCar_ ? s.hitsCar : s.hits, at);
    const auto any = [&](float part) { return static_cast<double>(world.random.next()) * part; };
    if (s.hammer) {
        // Towards the nearest camera's back
        const world::Camera* camera = nearestCamera(world, at);
        const V3 eye = camera ? camera->place.position : V3{};
        const physics::Pose place{at, physics::bringZ(at - eye)};
        std::array<V3, 16> speeds;
        for (V3& speed : speeds) {
            const f32 right = (any(kAny) - 1.0) * 10.0, above = (any(kAny) - 1.0) * 10.0;
            speed = rotate(place.turn, V3{right, above, 6});
        }
        if (const world::Ref<world::Pack> made = burst(world, s.sparks, at, inFlight(world, speeds))) made->setPlace(place);
        world::Frame& root = pack()->root();
        world.raise({0xe, pack(), &root, {{at, physics::bringZ(normal)}, root.speed(), nullptr, nullptr}, 0});
    } else {
        const V3 side = axisY(pack()->root().place().turn), &fast = car.speed().linear;
        std::array<V3, 32> speeds;
        for (V3& speed : speeds) {
            const double right = (any(kAny) - 1.0) * 16.0, ahead = (any(kAny) - 1.0) * 16.0;
            const f32 above = (any(kAnyUp) + 0.5) * 16.0;
            const double part = (right * side.x + side.z * above + side.y * ahead) * 0.75;
            const f32 awayY = side.y * part, awayZ = side.z * part;
            const f32 goesX = right - side.x * part, goesY = ahead - awayY;
            speed = {static_cast<double>(goesX) + fast.x, static_cast<double>(goesY) + fast.y, static_cast<double>(above) - awayZ + fast.z};
        }
        burst(world, s.sparks, at, inFlight(world, speeds));
    }
    if (!found || s.whatItHits.empty()) return;
    // The car's speed along the ground
    V3 slides = speedAt(*car.body, at);
    const double into = slides.x * normal.x + slides.z * normal.z + slides.y * normal.y;
    const f32 y2 = normal.y * into, z2 = normal.z * into;
    slides = {slides.x - normal.x * into, static_cast<double>(slides.y) - y2, static_cast<double>(slides.z) - z2};
    const world::Delivery there{{at, physics::bringZ(normal)}, {slides, {}}, nullptr, nullptr};
    world.send(data().whatItHits, this, &car, &there);
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponAxe, rerun::funcs::AxeShared, rerun::funcs::Axe);
}
