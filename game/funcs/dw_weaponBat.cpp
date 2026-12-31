// Baseball bat and chainsaw: a car holds them before it in two arms and strikes to the left and to the right in turn. The bat dents cars and throws them
// away, the saw runs as long as it is held and cuts them in two. The later versions' Scimitar is held as a saw, struck as a bat, and takes a part of a life
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "funcs/ai.h"
#include "funcs/car.h"
#include "funcs/flatten.h"
#include "funcs/match_parts.h"
#include "funcs/pull.h"
#include "funcs/slice.h"
#include "funcs/sprite.h"
#include "funcs/weapon.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/number.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::Pose;
using physics::Q4;
using physics::SoftBody;
using physics::SoftForm;
using physics::SoftPoints;
using physics::V3;

// Of each the saw's, the bat's and the Scimitar's (in the HD version: 0x4262c4, 0x4262cc, 0x4262d4), in seconds from the beginning of a stroke
constexpr f32 kForward[3] = {0.0833333358f, 0.0666666701f, 0.116666667f};  // 0x2b9c78: until then it is held back
constexpr f32 kSwing[3] = {0.266666681f, 0.200000003f, 0.233333334f};      // 0x27b518
const f32 kStruck[3] = {kSwing[0] + kForward[0], kSwing[1] + kForward[1], kSwing[2] + kForward[2]};  // 0x2b9c80
constexpr float kBackIn[3] = {0.233333334f, 0.200000003f, 0.233333334f};   // 0x27b520
const f32 kOver = static_cast<double>(kBackIn[0]) + kSwing[0] + kForward[0];  // 0x2b9c88: for both the saw's, which with the Scimitar's is the same

// The Scimitar, with its addresses in the HD version
constexpr uint8_t kScimitar = 1;  // Weapon::Shared::name
constexpr int kSwordUses = 9;     // 0xa8a1c: whatever its pack says
constexpr float kSwordCuts = 0x1.333332p-1f;  // HD 0xa802c, 0x3f199999 for saw and sword

constexpr double kUpperArm = 1, kLowerArm = 1;  // 0x27b504, 0x27b508
constexpr float kReach = 1.75f;                 // 0x2b9c58: 0.875 of both
constexpr float kHands = 0.4f;                  // 0x27b50c: from the middle of what they hold to each shoulder
// Where the two hands hold it, 0x28769c
const V3 kGrips[2][2] = {{{0.25, 0.125, 0}, {0.25 - 0.7f, 0.125 - 0.4f, 0}}, {{0, 0, 0.125}, {0, 0, -0.125}}};

constexpr float kLater = 16;         // 0x27b528: seconds until it plays about when nothing happens
constexpr float kPlays = 1.5f;       // 0x27b52c
constexpr float kMostMass = 4096;    // 0x27b538
constexpr float kAny = 6.103702e-05f;       // 0x27ae88: a random number times this is 0 to 2
constexpr float kAnyHalf = 3.051851e-05f;   // 0x27ae8c: 0 to 1
constexpr float kAnyAngle = 4.79383634e-05f;  // 0x27b578: 0 to pi/2
constexpr V3 kUpwards{0, 0, 1};             // 0x2c9d90
constexpr SoftForm kStraight{0, SoftForm::Straight}, kCurved{0, SoftForm::Curved};

struct BatShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    int uses = 10;                                       // +60
    float push = 32;                                     // +64
    bool bat = true;                                     // +68
    std::string halves, sparks;                          // +6c, +8c
    world::Ref<world::Object> swoosh, hits, hitsCar;     // +74, +7c, +84
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_MaxUses", uses), f("m1_Impulse", push), f("isBat", bat), f("sliceCar", halves), f("m1_HitFx", sparks);
        f("m1_SoundSwing", swoosh), f("m1_SoundHitWorld", hits), f("m1_SoundHitCar", hitsCar);
        if (f.has("isHandHeld")) {
            bool byHand = false;
            f("isHandHeld", byHand);  // the driver's own arm would swing it. No pack of the later versions has it set
        }
        if (name == kScimitar) uses = kSwordUses;
        stepList = 2, contactOrder = 1, drawsInWorld = true;  // 0x61f82
    }
};

// 0x61d40: a place before the shoulders and how it is held there. `aside`: -1 to 1; `reach`: a part of the arms' length
Pose held(float aside, float lift, float reach, float lean) {
    const V3 ahead{1, 0, lean * -0.25};
    const f32 most = aside * 1.5;
    V3 turn{lean * 0.375, 0, 1};
    physics::normalize(turn);
    turn = turn * most;
    const V3 at = rotate(physics::turnFrom(turn), ahead) * (static_cast<double>(kReach) * reach);
    turn = {static_cast<double>(turn.x) + turn.x, static_cast<double>(turn.y) + turn.y, static_cast<double>(turn.z) + turn.z};
    const V3 x = rotate(physics::turnFrom(turn), ahead);
    turn.y = static_cast<double>(turn.y) - lift;
    return {at, physics::bringZThenX(rotate(physics::turnFrom(turn), ahead), x)};
}

// 0x62190: an arm of two joints that puts its hand there, `to` seen from the shoulder. `side`: to which its elbow goes
void reachFor(physics::Frame& shoulder, const Pose& to, float frequency, float damping, float side) {
    physics::Frame& elbow = *shoulder.children.at(0);
    const Q4 way = physics::bringXY(to.position, axisZ(to.turn));
    const V3& p = to.position;
    const double x = p.x, y = p.y, z = p.z;
    const f32 cosine = (kUpperArm * kUpperArm + kLowerArm * kLowerArm - (x * x + y * y + z * z)) / (kUpperArm * kLowerArm + kUpperArm * kLowerArm);
    constexpr float kPi = 3.14159274f;  // 0x27b560
    double angle;
    if (!(cosine < 1)) angle = 0;
    else if (cosine <= -1) angle = kPi;
    else angle = physics::arcTangent(std::sqrt((1.0 + cosine) * (1.0 - cosine)), cosine);  // 0x1f54cc
    const f32 open = (kPi - angle) * side;
    const f32 lift = -static_cast<double>(side) * 0.70710678118654757;
    const double half = open * -0.5;
    const Q4 upper = physics::turnFrom({0.0 * half, lift * half, half * 0.707106769f});
    const Q4 first = multiply(way, upper), back = turnOver(upper, way);
    const double bend = open * 0.5, s = physics::sine(bend);
    const auto go = [&](physics::Frame& frame, const Q4& turn) { frame.joint->springTo({{}, turn}, true, false, frequency, damping, 4); };  // 0x62130
    go(elbow, {physics::cosine(bend), 0.0 * s, lift * s, s * 0.707106769f});
    go(shoulder, first);
    if (!elbow.children.empty()) go(*elbow.children[0], turnFromTo(back, to.turn));
}

class Bat final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    int capacity() const {  // HD 0xa8a1c–0xa8a48
        if (sword() || !world.setup.rules.overdrive()) return data().uses;
        return data().bat ? 10 : 14;
    }
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(capacity())}; }
    int killLine() override { return 0xfe; }                                                                         // 0x61c70
    double score(world::Pack* target, float wish, float reach) override {                                            // 0x61b80
        // HD 0xab180, PS2 0x295050. A computer waits for both the stroke and the return.
        if (state_ == Strikes || (world.setup.rules.overdrive() && state_ == Returns)) return 0;
        return Weapon::score(target, wish, reach);
    }

    void packActive(bool active) override {  // 0x635a0
        if (active) {
            left_ = capacity();
            rest();
            state_ = Rests;
            since_ = static_cast<float>(static_cast<double>(world.time()) + kLater);
        }
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x6418b
        if (message.kind == world::MessageKind::SetSwitch) wanted_ = static_cast<const world::SetSwitch&>(message).value == 1;
        else Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        meets(contact);
        return physics::Answer::Ignore;
    }

    void step() override;

    void show(world::Picture& picture) const override {  // 0x623b0
        if (data().bat || sword()) return;
        const physics::Frame& blade = *hand().children.at(0);
        const auto see = [&](const auto& in) {
            const V3 at = in(blade, {0, 0, 0.875}), end = in(blade, {0, 0, -0.125});
            return world::SeenSaw::Blade{at, at - end};
        };
        picture.saws.push_back({pack()->id, see(physics::softPoint), see(physics::softPointBefore)});
    }

    void drop() override {
        Weapon::drop();
        struck_.clear();
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(left_side_), h.add(hit_), h.add(wanted_), h.add(left_), h.add(since_), h.add(static_cast<uint8_t>(state_));
        if (sword() || world.setup.rules.overdrive()) h.add(heard_);
        for (const auto& it : struck_) h.add(it);
    }

private:
    enum State : uint8_t { Rests, Returns, Strikes };

    const BatShared& data() const { return static_cast<const BatShared&>(*shared); }
    bool sword() const { return data().name == kScimitar; }
    size_t times() const { return sword() || world.setup.rules.overdrive() ? 2 : data().bat; }
    void cuts(const physics::Contact& contact, world::Pack& whom);
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
    }
    const physics::Frame& hand() const { return *frame->body->children.at(0)->children.at(0)->children.at(0); }
    double any(float part) { return static_cast<double>(world.random.next()) * part; }
    double swung() const;  // how far the stroke is, as the angle ahead of the car
    void meets(const physics::Contact& contact);
    void throwAway(world::Pack& whom, const V3& at);
    void sparks(const V3& at);
    void strike();
    void rest();
    void idle(Pose& hands, float side);
    void lean(world::Pack& car, float aside, float slow, float frequency, float damping);
    void leanLater(world::Pack& car, double part, double side);

    bool left_side_ = false;   // +1c: to which side it strikes
    bool hit_ = false;         // +1d: something, with this stroke
    bool wanted_ = false;      // +1e: the trigger is held
    int left_ = 0;             // +20
    float since_ = 0;          // +24: when the stroke began, or when it plays about at the earliest
    State state_ = Rests;      // +28
    float heard_ = 0;          // HD +28: the Scimitar is not heard to hit more than four times a second
    std::vector<world::Weak<world::Pack>> struck_;  // +2c: by this stroke
};

void Bat::strike() {  // 0x62710
    if (sword()) world.shakePad(pack(), 0.25f, 0.7f, 0.25f, 5);
    else if (data().bat) world.shakePad(pack(), 0.7f, 0, 0.15f, 5);
    else world.shakePad(pack(), 0.5f, 0.7f, 0.75f, 5);
    state_ = Strikes;
    struck_.clear();
    left_side_ = !left_side_;
    since_ = static_cast<float>(static_cast<double>(world.time()) + 0.0078125);
    hit_ = false;
    if (!data().bat && !sword() && left_) left_--;
}

void Bat::rest() {  // 0x626a0
    if (data().bat || sword()) wanted_ = false;
    struck_.clear();
    if (world::Func* liner = pack()->find("dwSpeedLiner", false)) world::sendSwitch(*liner, 0);
    pack()->standAside(true);
    if (left_ < 1 && !world.setup.rules.overdrive()) pack()->detachLater(true);
}

double Bat::swung() const {
    const size_t timing = sword() || world.setup.rules.overdrive() ? 2 : 1;
    double part = (static_cast<double>(world.time()) - kForward[timing] - since_) / kSwing[timing];
    if (part < 0) part = 0;
    else if (part > 0.625) part = 0.625;
    const double angle = part * 2.7488937f - 0.47123894f;  // 0x27b5bc, 0x27b5b8
    return left_side_ ? angle : -angle;
}

void Bat::meets(const physics::Contact& contact) {  // 0x63650
    if (world.setup.rules.overdrive() && state_ == Rests) return;  // HD 0xa80b8
    if (contact.otherShape->byte(0x0f) & 0x11) return;
    const world::Ref<world::Pack> whom = contact.other->owner->pack.get();
    if (std::any_of(struck_.begin(), struck_.end(), [&](const auto& it) { return it.get() == whom.get(); })) return;
    struck_.emplace_back(whom.get());
    if (sword() || world.setup.rules.overdrive()) return cuts(contact, *whom);
    world::Pack& own = *holder();
    const bool bat = data().bat;
    const V3& at = contact.middle;
    if (!bat && whom->shared->cuttable) {
        V3 normal = axisZ(frame->place().turn);
        if (left_side_) normal = -normal;
        slice(*whom, *frame, normal, data().halves, 0.25f, &own, this, 0xc);
    } else {
        bool counts = false;
        if (bat && whom->kind() == 6) {
            counts = true;
            if (auto* flags = dynamic_cast<world::FlagCarrier*>(whom->find("rh_flagHandler", false))) flags->loseFlag(nullptr, true);
            dent(*whom, at, 0.5f, &own, this, 8);
            if (left_) left_--;
            if (whom->player)
                if (auto* ai = dynamic_cast<Ai*>(own.find("rtf_ai", false))) ai->giveUp(*whom);
        }
        // The bat throws away what can move and breaks what cannot, the saw breaks what can break
        bool found = false;
        for (int i = 0; i < 2 && !found; i++) {
            if (i == bat) {
                if (!whom->shared->brittle) continue;
                whom->hurt(whom->root(), 1, &own, this, at, contact.normal);
                counts = !hit_;
                found = true;
            } else if (whom->isRoot() && (!whom->contacts.empty() || !physics::isFixed(*whom->root().body))) {
                if (!hit_) counts = true;
                throwAway(*whom, at);
                found = true;
            }
        }
        if (found) {
            if (!counts) return;
        } else {
            if (hit_) return;
            // The ground
            const V3 up = axisZ(own.root().place().turn);
            if (!(std::abs(up.z * contact.normal.z + contact.normal.y * up.y + up.x * contact.normal.x) < 0.875)) return;
        }
    }
    hit_ = true;
    hear(whom->driven ? data().hitsCar : data().hits, at);
    world.shakePad(&own, 0.75f, 0.75f, 0.25f, 8);
    if (whom->kind() == 6) {
        if (bat) world.shakePad(whom.get(), 0.875f, 0.875f, 0.25f, 8);
        else world.shakePad(whom.get(), 0.4f, 0.9f, 0.25f, 8);
    }
    sparks(at);
}

// 0xa8048 of the HD version: it takes a part of a life, and nothing but a last one breaks
void Bat::cuts(const physics::Contact& contact, world::Pack& whom) {
    world::Pack& own = *holder();
    const V3& at = contact.middle;
    const bool car = whom.kind() == 6, still = physics::isFixed(*whom.root().body);
    if (still && !whom.shared->brittle) {  // the ground
        const V3 up = axisZ(own.root().place().turn);
        if (std::abs(up.z * contact.normal.z + contact.normal.y * up.y + up.x * contact.normal.x) > 0.875) return;
    }
    // HD 0xa83bc, 0xa8424. The saw spends its use on striking. The other two spend one per car hit.
    bool lives = whom.active;
    const bool bat = !sword() && data().bat;
    if (sword() || whom.driven || whom.shared->brittle) {
        if (bat) {
            lives = impact(whom, {0.48f, 4, &own, this, false, false, physics::Pose{contact.middle, physics::bringZ(contact.normal)}}, -contact.normal, 0.75f, 0.25f);
        } else {
            V3 normal = axisZ(frame->place().turn);
            if (left_side_) normal = -normal;
            lives = slash(whom, {kSwordCuts, 5, &own, this}, at, -contact.normal, 0, nullptr,
                          {sword() ? nullptr : frame.get(), normal, data().halves, 0.25f});
        }
    }
    if (car && (bat || sword()) && left_) left_--;
    if (whom.player)
        if (auto* ai = dynamic_cast<Ai*>(own.find("rtf_ai", false))) ai->giveUp(whom);
    if (lives && whom.isRoot() && !still) {
        V3 up = kUpwards;
        if (const Car* driven = carOf(own); driven && dot(driven->ground(), driven->ground()) != 0) up = driven->ground();
        physics::Axes axes;
        axes[0] = axisX(own.root().place().turn), axes[2] = up;
        straighten(axes, 2, 0);
        const double angle = swung();
        // HD 0x4b2ce0, PS2 0x333530, shared impulse +64. The earlier bat and saw packs have smaller impulses.
        const bool earlier = !sword() && pack()->shared->data.layout == pita::Layout::Xbox;
        const double push = earlier ? (bat ? 96 : 24) : data().push;
        pushAhead(whom, at, axes[0] * physics::cosine(angle) + axes[1] * physics::sine(angle), push, own.root());
    }
    hit_ = true;
    if (static_cast<double>(heard_) + 0.25 < world.time()) hear(whom.driven ? data().hitsCar : data().hits, at), heard_ = world.time();
    world.shakePad(&own, 0.75f, 0.75f, 0.25f, 8);
    if (car) world.shakePad(&whom, bat ? 0.875f : 0.4f, bat ? 0.875f : 0.9f, 0.25f, 8);
}

void Bat::throwAway(world::Pack& whom, const V3& at) {  // 0x6381a
    const world::Frame& me = holder()->root();
    physics::Frame& body = *whom.root().body;
    const f32 angle = swung();
    V3 up = kUpwards;
    if (const Car* car = carOf(*holder())) {
        const V3& ground = car->ground();
        if (static_cast<double>(ground.x) * ground.x + static_cast<double>(ground.y) * ground.y + static_cast<double>(ground.z) * ground.z != 0) up = ground;
    }
    physics::Axes axes;
    axes[0] = axisX(me.place().turn), axes[2] = up;
    straighten(axes, 2, 0);
    const double sine = physics::sine(static_cast<double>(angle));
    const f32 cosine = physics::cosine(static_cast<double>(angle));
    const f32 sx = axes[1].x * sine, sy = axes[1].y * sine, cz = axes[0].z * cosine;
    const V3 way{axes[0].x * cosine + sx, axes[0].y * cosine + sy, cz + axes[1].z * sine};
    if (Car* car = carOf(whom)) car->takeOver(0.125, 2, 0x04);

    const float push = data().push;
    const V3 &a = me.speed().linear, &b = body.speed.linear;
    f32 fast = push * 1.25;
    const f32 wanted = (static_cast<double>(a.x) - b.x) * way.x + (static_cast<double>(a.z) - b.z) * way.z + (static_cast<double>(a.y) - b.y) * way.y + push * 0.625;
    if (fast < wanted) fast = wanted;
    V3 arm = at - body.pose.position;
    shortenArm(body, arm);
    arm = arm * 0.5;
    double mass = physics::wholeBody(body).bundledMass;
    if (kMostMass < mass) mass = kMostMass;
    mass *= physics::kStepRate;
    const double along = fast * mass, rise = push * 0.25 * mass;
    const f32 alongX = way.x * along, alongY = way.y * along, riseY = up.y * rise, riseZ = up.z * rise;
    const V3 force{up.x * rise + alongX, static_cast<double>(riseY) + alongY, riseZ + way.z * along};
    shortenArm(body, arm);
    world.space->push(body, {force, cross(arm, force)});  // 0x1a7620
}

void Bat::sparks(const V3& at) {
    std::array<V3, 16> speeds;
    if (data().bat) {  // 0x63c79: half of them the way it strikes, half back, seen from the nearest camera
        const world::Camera* camera = nearestCamera(world, at);
        const Pose place{at, physics::bringZ(at - (camera ? camera->place.position : V3{}))};
        const double angle = swung();
        world::Pack& own = *holder();
        const V3 way = rotate(own.root().place().turn, V3{physics::cosine(angle), physics::sine(angle), -0.5});
        const V3 fast = rotateBack(place.turn, way) * 24.0, mine = rotateBack(place.turn, own.root().speed().linear);
        const V3 two[2] = {mine - fast, fast + mine};
        for (size_t i = 0; i < speeds.size(); i++) {
            const f32 x = (any(kAny) - 1.0) * 10.0, y = (any(kAny) - 1.0) * 10.0, z = (any(kAny) - 1.0) * 10.0;
            speeds[i] = V3{x, y, z} + two[i & 1];
        }
        const world::Ref<world::Pack> made = burst(world, data().sparks, at, inFlight(world, speeds));
        if (!made) return;
        made->setPlace(place);
        world.raise({8, made.get(), &made->root(), {{at, physics::bringZ(way)}, {}, nullptr, nullptr}, 0});
    } else {  // 0x63d39: from the blade's side
        const physics::Axes axes = axesOf(frame->place().turn);
        const float spread = left_side_ ? -64 : 64;
        for (V3& speed : speeds) {
            const f32 x = (any(kAny) - 1.0) * 8.0, y = (any(kAnyHalf) - 0.25) * spread;
            const double z = any(kAny) - 1.0;
            speed = fromAxes(axes, {x, y, z + z});
        }
        burst(world, data().sparks, at, inFlight(world, speeds));
    }
}

void Bat::idle(Pose& hands, float side) {
    const bool bat = data().bat || sword();
    world::Pack* car = pack()->holder();
    if (!bat && car && car->player) world.shakePad(car, 0.25f, 0.125f, 0.125f, 4);
    f32 aside = side * 0.325f;
    const float now = world.time();
    if (world.setup.rules.overdrive() || sword()) {
        if (bat && now > since_ && (static_cast<double>(now) - since_) / kPlays > 1) since_ = static_cast<float>(static_cast<double>(now) + kLater);
    } else if (now > since_ && bat) {
        const double part = (static_cast<double>(now) - since_) / kPlays;
        if (part > 1) since_ = static_cast<float>(static_cast<double>(now) + kLater);
        else aside = ((static_cast<int64_t>(std::nearbyint(part * 5.0 - 0.5)) & 1) - 0.5) * side;
    }
    hands = held(aside, 2, 0.25f, bat ? (world.setup.rules.overdrive() || sword() ? 0.0f : 1.0f) : 0.5f);
    // It lags behind when the car is pushed about
    V3 pushed = rotateBack(frame->place().turn, frame->body->joint->acceleration().linear);
    physics::limitLength(pushed, 64);
    if (static_cast<double>(pushed.x) * pushed.x + static_cast<double>(pushed.y) * pushed.y + static_cast<double>(pushed.z) * pushed.z > 64) {
        const double later = static_cast<double>(now) + kLater;
        if (later > since_) since_ = static_cast<float>(later);
    }
    hands.position = hands.position - pushed * 0.0078125;
    turnBy(hands.turn, cross(kUpwards, pushed) * -0.015625);
    hands.position.z += (kUpperArm + kLowerArm) * 0.5;
    if (bat) return;
    // The saw shakes, and the car and what holds it with it
    const double shake = (world.ticks() >> 2 & 1) - 0.5, angle = any(kAnyAngle);
    const f32 rises = physics::cosine(angle) * shake, goes = physics::sine(angle) * shake;
    physics::SoftBodies& soft = world.space->softBodies();
    if (car)
        if (SoftBody* body = soft.bend(*car->root().body); body && body->form().kind == SoftForm::Curved) {
            SoftPoints by{kCurved, std::vector<V3>(7)};
            by.at[6].z = rises * 0.5, by.at[6].y = goes * 0.25;
            push(*body, by);
        }
    if (SoftBody* body = soft.bend(*frame->body)) {
        const SoftPoints by{kStraight, std::vector<V3>(4, V3{0, goes * 0.5, rises * 0.5})};
        swell(*body, 4, 8, 0.25);
        push(*body, by);
    }
}

// The car leans the way it strikes
void Bat::lean(world::Pack& car, float aside, float slow, float frequency, float damping) {
    SoftBody* body = world.space->softBodies().bend(*car.root().body);
    if (!body || body->form().kind != SoftForm::Curved) return;
    const std::vector<V3> r = body->rest(kCurved).at;
    const V3 end = r[2] * 0.5;
    const f32 x = (static_cast<double>(r[1].x) + r[0].x) * 0.25, z = static_cast<double>(r[1].z) + r[0].z, z4 = z * 0.25;
    const V3 middle{x + r[2].x * 0.5, (static_cast<double>(r[0].y) + r[1].y) * 0.25 + r[2].y * 0.5, static_cast<double>(z4) + end.z};
    const V3 about = physics::between(r[3], 0.375, middle);
    const Q4 turn = physics::turnFrom(data().bat ? V3{slow * -0.5, static_cast<double>(slow) * slow * -0.75, aside * 0.5}
                                                 : V3{aside * -0.375, static_cast<double>(slow) * slow * -0.15f, aside * 0.375});
    SoftPoints by{kCurved, std::vector<V3>(7)};
    for (size_t i = 2; i < by.at.size(); i++) {
        const V3 to = rotate(turn, r[i] - about);
        const f32 y = static_cast<double>(to.y) + about.y, high = static_cast<double>(to.z) + about.z;
        by.at[i] = {static_cast<double>(to.x) + about.x - r[i].x, static_cast<double>(y) - r[i].y, static_cast<double>(high) - r[i].z};
        if (i == 2) by.at[i] = by.at[i] * 0.5;
    }
    const double longer = 1.5 - static_cast<double>(aside) * aside * 0.5;
    for (size_t i = 4; i < 7; i++) by.at[i].x = longer * by.at[i].x;
    swell(*body, 4, frequency, damping);
    push(*body, by);
}

// 0xaa700: its middle and its front go along a curve each
void Bat::leanLater(world::Pack& car, double part, double side) {
    SoftBody* body = world.space->softBodies().bend(*car.root().body);
    if (!body || body->form().kind != SoftForm::Curved) return;
    const double left = 1 - part, a = left * left, b = left * 2 * part, c = part * part, size = world.space->softBodies().shape(*car.root().body)->half.x;
    const V3 middle{a * -0.25 + b * 0.25, (a * -0.25 + b * 0.25 + c * -0.125) * side, a * 0.5 + c * -0.25};
    const V3 front{b - a, (a * -0.5 + c * 0.375) * side, a};
    swell(*body, 4, 8, 0.25);
    if (const auto by = body->bent({V3{}, middle * size, front * size}, true)) push(*body, *by);
}

void Bat::step() {  // 0x627a0
    // HD 0xaa570–0xaa8a0, PS2 0x293e20. Same stroke and lean for all three, with two grips.
    const bool later = world.setup.rules.overdrive() || sword();
    const size_t kind = data().bat || sword(), times = this->times();  // the Scimitar is held as the bat is
    world::Pack* car = pack()->holder();
    if (wanted_ && state_ != Strikes && left_ > 0) strike();
    const float side = left_side_ ? 1.0f : -1.0f;
    float frequency = 2, damping = 0.75;
    Pose hands;
    if (state_ == Rests) {
        if (kind && world.time() > since_) frequency = 3;
        if (later) frequency = static_cast<double>(world.time()) - since_ < kStruck[times] + 0.75 ? 2 : 6, damping = 0.5;
        idle(hands, side);
    } else {
        const f32 passed = static_cast<double>(world.time()) - since_;
        double part;
        if (passed > kStruck[times]) {
            if (state_ != Returns) {
                state_ = Returns;
                rest();
            }
            if (passed > kOver) state_ = Rests, since_ = 0;
            frequency = later ? 8 : 6, damping = 0.25;
            part = 1.0 - (static_cast<double>(passed) - kStruck[times]) / (kBackIn[times] * 8.0);
        } else if (passed > kForward[times]) {
            if (static_cast<double>(passed) - world.stepLength() < kForward[times])
                if (world::Func* liner = pack()->find("dwSpeedLiner", false)) world::sendSwitch(*liner, 1);
            frequency = later ? 8 : 24, damping = later ? 0.25 : 0.875;
            part = (static_cast<double>(passed) - kForward[times]) / kSwing[times];
        } else {
            if (static_cast<double>(passed) + world.stepLength() > kForward[times]) {
                hear(data().swoosh, frame->place().position);
                pack()->standAside(false);
            }
            frequency = later ? 8 : 24, damping = later ? 0.25 : 1;
            part = 0;
        }
        const double whole = part;
        part = (part - 0.5) * 2;
        const f32 aside = part * side;
        const f32 slow = ((part > 0 ? 0.0 : side * part) + aside) * 0.5;
        const double square = static_cast<double>(slow) * slow;
        hands = later ? held(aside, 0.125f, 0.5f, 0.375f)
                : kind ? held(aside, static_cast<float>(square * square * 0.125 + 0.125), static_cast<float>(1.0 - std::abs(static_cast<double>(aside)) * 0.5), 0.75f)
                     : held(aside, 0.125f, 0.5f, 0.375f);
        if (car && later) leanLater(*car, whole, side);
        else if (car) lean(*car, aside, slow, frequency, damping);
    }
    // Both hands to it
    const bool reverse = left_side_ == (state_ != Strikes);
    if (kind && later) turnAbout(hands.turn, 2, reverse ? -1.25f : 1.25f);
    else if (!kind && (later ? reverse : !left_side_)) turnAbout(hands.turn, 2, 3.14159274f);
    for (size_t i = 0; i < 2; i++) {
        const V3 grip = rotate(hands.turn, kGrips[kind][i]);
        const V3& at = hands.position;
        const double shoulder = i ? kHands : -kHands;
        reachFor(*frame->body->children.at(i), {{static_cast<double>(grip.x) + at.x, static_cast<double>(grip.y) + at.y + shoulder, static_cast<double>(grip.z) + at.z}, hands.turn},
                 frequency, damping, i ? 1.0f : -1.0f);
    }
    if (later && !left_ && state_ == Rests) pack()->detachLater(true);  // PS2 0x294fd4
    // The bat's club gets thick and the saw's blade long in a stroke
    physics::Frame& end = const_cast<physics::Frame&>(data().bat ? hand() : *hand().children.at(0));
    SoftBody* body = world.space->softBodies().bend(end);
    if (!body) return;
    SoftPoints by{kStraight, std::vector<V3>(4)};
    if (state_ != Rests) {
        by = body->rest(kStraight);
        for (V3& p : by.at) p = kind ? V3{p.x * 0.625, p.y * 0.625, p.z * 0.75} : V3{p.x, p.y, static_cast<double>(p.z) + p.z};
    }
    if (!kind) {
        const f32 shake = ((world.ticks() >> 2 & 1) - 0.5) * 1.5;
        by.at[0].z = static_cast<double>(shake) + by.at[0].z, by.at[1].z = static_cast<double>(by.at[1].z) - shake;
    }
    swell(*body, 4, 12, 1);
    push(*body, by);
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dw_weaponBat, rerun::funcs::BatShared, rerun::funcs::Bat);
}
