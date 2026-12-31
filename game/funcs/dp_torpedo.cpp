// What a launcher throws: a cleaver flies ahead, lies about for a while and comes back to the hand, a saw blade rolls away as a car of its own that a
// computer drives, eats its way through the ground and carries off whom it catches. In the later versions also a sheep (no tunnel): it runs, rams whom it
// meets and explodes
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/planner.h"
#include "funcs/pull.h"
#include "funcs/slice.h"
#include "funcs/sprite.h"
#include "funcs/thrown.h"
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

using physics::Answer;
using physics::f32;
using physics::Motion;
using physics::Pose;
using physics::SoftBody;
using physics::V3;

constexpr V3 kUpwards{0, 0, 1};             // 0x2c9d90
constexpr V3 kSizes[2] = {{0.5, 0.5, 0.5}, {0.25, 0.25, 0.25}};  // 0x28eb78: in the hand
constexpr float kRolls = 16, kSlow = 3;     // 0x27cad0, 0x27cad4
constexpr float kRuns = 15;                // HD 0x5b028: a sheep
constexpr float kLies = 3;                  // 0x27cad8
constexpr float kCarries = 0.4f;            // 0x27cadc
constexpr double kStill = 12;               // 0x277a18: square of a speed
constexpr float kAny = 6.103702e-05f;       // 0x27ae88: a random number times this is 0 to 2
constexpr float kAnyHalf = 3.051851e-05f;   // 0x27ae8c: 0 to 1

struct TorpedoShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    world::Ref<world::Object> hits, hitsCar;   // +34, +3c
    int uses = 0;                              // +44: nobody reads it
    std::string halves, tunnel, sparks;        // +48, +50, +58
    bool saw = false;                          // +60
    bool sheep() const { return saw && tunnel.empty(); }
    void load(world::Fields& f) override {
        f("soundHitWorld", hits), f("soundHitCar", hitsCar), f("m1_MaxUses", uses), f("m1_SlicedPack", halves), f("m1_TunnelPiece0", tunnel);
        f("m1_smokeEmmisions", sparks), f("isSaw", saw);
        stepList = 1, contactOrder = 3;  // 0xa94d0
    }
};

// 0x1e4770: how far 0 is from the line between two places, squared
double wayToLine(const V3& from, const V3& to) {
    const f32 x = 0.0 - from.x, y = 0.0 - from.y;
    const double z = 0.0 - from.z;
    const f32 dx = to.x - from.x, dy = to.y - from.y;
    const double wide = to.z - from.z;
    const f32 dz = wide;
    const f32 along = dx * x + dy * y + wide * z, whole = dz * dz + dy * dy + dx * dx;
    if (along <= 0) return z * z + y * y + x * x;
    if (whole <= along) return to.y * to.y + to.x * to.x + to.z * to.z;
    const double part = along / whole;
    const f32 leftX = x - dx * part, leftY = y - dy * part;
    const double leftZ = z - dz * part;
    return leftX * leftX + leftZ * leftZ + leftY * leftY;
}

double squareOf(const V3& v) { return v.x * v.x + v.y * v.y + v.z * v.z; }

class Torpedo final : public world::Func, public Thrown {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xab790
        caught_.clear();
        if (active) settle();
        else target_ = {}, by_ = {}, weapon_ = {};
    }
    void linksChanged() override { caught_.clear(), settle(); }

    void thrown(world::Pack* target, world::Pack& by, world::Object& weapon) override { target_ = target, by_ = &by, weapon_ = dynamic_cast<Weapon*>(&weapon); }  // from 0x9bc40
    void flying(world::Pack& by, world::Object* weapon) override;

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xaae00
        if (message.kind == world::MessageKind::Spawned) {
            pack()->notes.get<world::CannotPickUpFlags>().on = true;
            pack()->standAside(true);
            if (SoftBody* body = world.space->softBodies().bend(blade())) swell(*body, 4, 4, 1), body->scale(kSizes[data().saw]);
        }
        Func::receive(message, delivery);
    }

    Answer contact(const physics::Contact& contact) override;
    void step() override;

    void drop() override {
        caught_.clear();
        target_ = {}, by_ = {}, weapon_ = {};
        Func::drop();
    }
    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(static_cast<uint8_t>(state_)), h.add(last_.position), h.add(last_.turn), h.add(began_), h.add(until_), h.add(heard_), h.add(target_), h.add(by_), h.add(weapon_);
        for (const Caught& c : caught_) h.add(c.pack), h.add(c.at), h.add(c.until);
    }

private:
    enum State : uint8_t { Held, Flies, Lies };
    struct Caught {
        world::Ref<world::Pack> pack;
        V3 at;            // in the blade's frame
        float until = 0;  // then it is cut in two
    };

    const TorpedoShared& data() const { return static_cast<const TorpedoShared&>(*shared); }
    physics::Frame& blade() const { return data().saw ? *frame->body->children.at(0) : *frame->body; }  // 0xa9d50
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
        heard_ = world.time();
    }
    double any(float part) { return static_cast<double>(world.random.next()) * part; }
    void sooner(double after) {  // 0x4f510
        const float then = static_cast<float>(static_cast<double>(world.time()) + after);
        if (then < until_) until_ = then;
    }
    void settle();
    void cut(world::Pack& whom) { slice(whom, *frame, axisY(frame->place().turn), data().halves, 0, by_.get(), weapon_.get(), 0xc); }
    void carry();
    void leave();
    bool roll();
    void comeBack(float left);
    void turnBlade();
    void tunnel();
    void catches(world::Pack& whom, const physics::Contact& contact);
    void cuts(world::Pack& whom);
    Answer rams(const physics::Contact& contact);

    State state_ = Held;              // +14
    Pose last_;                       // +18: of the last piece of its tunnel
    float began_ = 0;                 // +34
    float until_ = 0;                 // +38
    float heard_ = 0;                 // +3c
    world::Ref<world::Pack> target_;  // +40
    world::Ref<world::Pack> by_;      // +44
    world::Ref<Weapon> weapon_;       // +48
    std::vector<Caught> caught_;      // +4c
};

void Torpedo::settle() {
    world::switchSlot(*pack(), 9, !pack()->holder());
    if (data().saw)
        if (Car* car = carOf(*pack())) car->headlong = true;
}

// HD 0x59b88, PS2 0x2792c0. One cut per victim, without carrying it off.
Answer Torpedo::rams(const physics::Contact& contact) {
    const world::Ref<world::Pack> whom = contact.other->owner->pack->rootPack();
    if (data().saw) {
        if (pack()->damage == 4 || pack()->damage == 2) return Answer::Go;
        // PS2 0x193ab0, HD 0x25c2cc. The ram cone is tested against the root of the victim.
        V3 way = pointBack(frame->place(), whom->root().place().position);
        physics::normalize(way);
        if (way.y > 0.5 || way.x <= 0.5) return Answer::Go;
    }
    if (contact.otherShape->byte(0x0f) & 1) return Answer::Ignore;
    // PS2 0x2792c0, HD 0x59ea4. Only the sheep spares its owner for the whole run.
    if (whom == by_ && (began_ + 1.0f >= world.time() || state_ == Lies || data().sheep())) return Answer::Stop;
    if (!data().saw && state_ == Flies && contact.speed >= 16) {
        const V3& v = frame->speed().linear;
        if (-dot(contact.normal, v) >= 0.75 * std::sqrt(dot(v, v))) sooner(0.25);
    }
    if (whom->body->still || std::any_of(caught_.begin(), caught_.end(), [&](const Caught& c) { return c.pack == whom; })) return Answer::Go;
    caught_.push_back({whom, {}, 0});  // each one once
    world.shakePad(whom.get(), 0.875f, 0.875f, 0.375f, 8);
    if (whom->driven) {
        hear(data().hitsCar, frame->place().position);
        if (data().sheep()) until_ = 0;
        else if (data().saw && whom->kind() == 6) sooner(2);
    } else if (static_cast<double>(heard_) + 0.25 < world.time()) {
        hear(data().hits, contact.middle);
    }
    if (!(contact.speed > 8)) return Answer::Go;
    slash(*whom, {data().saw ? 1.0 : 0x1.999998p-1, data().saw ? 9 : 5, by_.get(), weapon_.get()}, contact.middle, -contact.normal,
          16, frame.get(), {data().sheep() ? nullptr : frame.get(), axisY(frame->place().turn), data().halves, 0});
    return Answer::Stop;
}

Answer Torpedo::contact(const physics::Contact& contact) {
    if (world.setup.rules.overdrive()) return rams(contact);
    world::Ref<world::Pack> whom = contact.other->owner->pack.get();
    const world::Ref<world::Pack> root = whom->rootPack();
    if (std::any_of(caught_.begin(), caught_.end(), [&](const Caught& c) { return c.pack == root; })) return Answer::Stop;
    const bool saw = data().saw;
    const Pose& place = frame->place();
    if (saw) {
        if (pack()->damage == 4 || pack()->damage == 2) return Answer::Go;
        V3 way = pointBack(place, whom->root().place().position);
        physics::normalize(way);
        if (way.y > 0.5 || way.x <= 0.5) return Answer::Go;  // only what comes before it, and not from its left
    }
    if (contact.otherShape->byte(0x0f) & 1) return Answer::Ignore;
    if (!whom->active || !whom->shallBeActive || (root == by_ && (static_cast<double>(began_) + 1.0 >= world.time() || state_ == Lies))) return Answer::Stop;

    bool strange = false;
    Answer answer = Answer::Stop;
    while (!whom->shared->cuttable) {
        if (whom->shared->brittle) {
            whom->hurt(whom->root(), 1, by_.get(), weapon_.get(), contact.middle, contact.normal);
            strange = true;
            break;
        }
        if (world::Pack* on = whom->holder()) {
            whom = on;
            continue;
        }
        physics::Frame& body = *whom->root().body;
        const physics::JointKind kind = physics::jointOf(body).kind();
        if (kind == physics::JointKind::Free || kind == physics::JointKind::FreePoint) {
            // Nothing of it breaks: it is pushed along, 8 faster than what threw this
            const world::Frame& me = pack()->rootPack()->root();
            const V3 ahead = axisX(me.place().turn), &a = me.speed().linear, &b = body.speed.linear;
            const f32 wanted = a.z * ahead.z + a.y * ahead.y + ahead.x * a.x + 8.0;
            const double now = b.z * ahead.z + b.y * ahead.y + ahead.x * b.x;
            if (now < wanted) world.space->push(body, ahead * ((static_cast<double>(wanted) - f32(now)) * physics::wholeBody(body).bundledMass * physics::kStepRate), contact.middle);
        } else {
            if (saw || contact.speed < 16 || state_ != Flies) return Answer::Go;
            const V3 &v = frame->speed().linear, &n = contact.normal;
            const double into = -(v.z * n.z + v.y * n.y + n.x * v.x);
            if (std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) * 0.75 <= into) sooner(0.25);
            answer = Answer::Go;
        }
        strange = true;
        break;
    }
    if (!strange) {
        if (saw && whom->isRoot()) catches(*whom, contact);
        else cuts(*whom);
        world.shakePad(whom.get(), 0.875f, 0.875f, 0.375f, 8);
        if (whom->driven) {
            hear(data().hitsCar, place.position);
            if (whom->kind() == 6 && saw) sooner(2);
            return answer;
        }
    }
    if (static_cast<double>(heard_) + 0.25 < world.time()) hear(data().hits, contact.middle);
    return answer;
}

// It hangs on the blade for a while before it is cut
void Torpedo::catches(world::Pack& whom, const physics::Contact& contact) {  // 0xab078
    const V3 off = contact.point - contact.otherPoint;
    V3 at = pointBack(frame->place(), off + whom.root().place().position);
    at = {0, at.y * 0.325f, at.z * 0.5};
    caught_.push_back({&whom, at, static_cast<float>(static_cast<double>(world.time()) + kCarries)});
    auto& cues = whom.notes.get<world::DriverCues>();
    using Cues = world::DriverCues;
    cues.bits = (cues.bits & ~(Cues::kHurt | Cues::kFellBack)) | 2 | 2 << Cues::kFellBackShift | Cues::kHelpless | Cues::kThreatened;
    cues.who = by_;
    physics::Frame& body = *frame->body;
    V3 way = body.speed.linear;
    physics::normalize(way);
    physics::pushToSpeed(body, {way * 12.0, {}}, 4);
    if (Car* car = carOf(*pack())) car->takeOver(1.5, 2, 0, 0.125f);
}

void Torpedo::cuts(world::Pack& whom) {  // 0xab2b9
    physics::Frame& body = *frame->body;
    cut(whom);
    if (whom.kind() == 6 && whom.player) {
        const V3 &to = whom.root().place().position, &from = body.pose.position;
        const double x = to.x - from.x;
        const f32 y = to.y - from.y, z = to.z - from.z, z2 = z + z;
        physics::pushToSpeed(body, {{x + x, y + y, z2 + 2.0}, axisY(body.pose.turn) * 16.0}, 4);
        until_ = static_cast<float>(static_cast<double>(world.time()) + 0.625);
    }
    std::array<V3, 64> speeds;
    const std::span<V3> all = std::span(speeds).first(whom.kind() == 6 ? 64 : 32);
    const physics::Q4 turn = physics::along(body.speed.linear);
    const V3 from = body.pose.position;
    for (V3& speed : all) {
        const f32 x = any(kAnyHalf) * 40.0, y = (any(kAny) - 1.0) * 8.0, z = any(kAnyHalf) * 40.0;
        speed = rotate(turn, {x, y, z});
    }
    burst(world, data().sparks, from, inFlight(world, all));
}

void Torpedo::carry() {
    for (size_t i = caught_.size(); i-- > 0;) {
        const Caught c = caught_[i];
        if (!c.pack->active) {
            caught_.erase(caught_.begin() + static_cast<std::ptrdiff_t>(i));
        } else if (static_cast<double>(c.until) - world.time() <= 0) {
            cut(*c.pack);
            caught_.erase(caught_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            if (world::Camera* camera = world.cameraOf(c.pack.get())) camera->standStill(2);
            const physics::Frame& own = *frame->body;
            const V3 at = point(own.pose, c.at), &now = c.pack->root().place().position;
            V3 speed = physics::speedAt(own, at);
            // To its place on the blade, but not along the blade's way
            const f32 x = (at.x - now.x) * 16.0, high = at.z - now.z;
            speed = {x + speed.x, (at.y - now.y) * 16.0 + speed.y, high * 16.0 + speed.z};
            const V3 ahead = axisX(own.pose.turn);
            const double along = ahead.z * speed.z + ahead.y * speed.y + ahead.x * speed.x;
            const f32 alongY = ahead.y * along, alongZ = ahead.z * along;
            speed = {speed.x - ahead.x * along, speed.y - alongY, speed.z - alongZ};
            physics::pushToSpeed(*c.pack->root().body, {speed, own.speed.angular}, 7);
        }
    }
}

void Torpedo::step() {  // 0xaa040
    const bool saw = data().saw, sheep = data().sheep();
    if (!world.setup.rules.overdrive()) carry();
    if (pack()->rootPack() != pack()) {
        state_ = Held;
        if (SoftBody* body = world.space->softBodies().bend(blade()); body && !sheep) body->grow(kSizes[saw]);
        return;
    }
    if (state_ == Held) {
        leave();
    } else if (state_ == Flies) {
        if (!saw) {
            if (squareOf(pack()->root().speed().linear) <= kStill) sooner(0.625);
            if (world.time() < until_) return;
            state_ = Lies;
            until_ = static_cast<float>(static_cast<double>(world.time()) + kLies);
            return;
        }
        if (!roll()) return;
    } else {
        const f32 left = static_cast<double>(until_) - world.time();
        if (left <= 0) return pack()->setDamage(5);
        comeBack(left.value());
    }
    if (saw) turnBlade();
}

void Torpedo::leave() {
    const bool saw = data().saw;
    began_ = world.time();
    last_ = {};
    if (world.setup.rules.overdrive()) {  // the launcher has thrown it already
        until_ = static_cast<float>(static_cast<double>(world.time()) + (data().sheep() ? kRuns : saw ? kRolls : 0.75));
        state_ = Flies;
        return;
    }
    Pose place = pack()->root().place();
    const V3 carried = by_ ? by_->root().speed().linear : V3{};
    V3 way;
    if (!weapon_->acts()) {
        way = axisX(place.turn);
    } else if (target_ && !saw) {
        const physics::Q4& turn = weapon_->frame->place().turn;
        way = rotateBack(turn, weapon_->aim(*target_, 0));
        const double root = std::sqrt(way.z * way.z + way.y * way.y), least = root + root;
        if (way.x < least) way.x = least, physics::normalize(way);
        way = rotate(turn, way);
    } else {
        way = axisX(uprightPlace(*by_).turn);
    }
    if (saw) {
        until_ = static_cast<float>(static_cast<double>(world.time()) + kRolls);
        place.turn = physics::bringXY(way, axisZ(place.turn));
        pack()->setPlace(place, false);
        const f32 y = way.y * 48.0, z = way.z * 48.0, high = z + carried.z;
        physics::pushToSpeed(*frame->body, {{way.x * 48.0 + carried.x, y + carried.y, high + 5.0}, {}}, 4);
        if (Car* car = carOf(*pack())) world::sendSwitch(*car, 1);
    } else {
        until_ = static_cast<float>(static_cast<double>(world.time()) + 0.75);
        const f32 y = way.y * 64.0, z = way.z * 64.0;
        physics::pushToSpeed(*frame->body, {{way.x * 64.0 + carried.x, y + carried.y, z + carried.z}, axisY(place.turn) * 24.0}, 4);
    }
    pack()->standAside(false);
    state_ = Flies;
}

void Torpedo::flying(world::Pack& by, world::Object* weapon) {
    by_ = &by, weapon_ = dynamic_cast<Weapon*>(weapon);
    began_ = world.time();
    last_ = {};
    until_ = static_cast<float>(static_cast<double>(world.time()) + (data().sheep() ? kRuns : data().saw ? kRolls : 0.75));
    if (data().saw && !world.setup.rules.overdrive())
        if (Car* car = carOf(*pack())) world::sendSwitch(*car, 1);
    pack()->standAside(false);
    state_ = Flies;
}

// A saw rolls on. False: it is at its end
bool Torpedo::roll() {
    // HD 0x5b04c, PS2 0x278470. Look on this projectile even when
    // its driver is switched off. The launcher supplies the first target.
    world::Ref<Planner> planner;
    if (world.setup.rules.overdrive()) {
        if (began_ + 1.0f < world.time()) planner = dynamic_cast<Planner*>(pack()->find("rtf_ai", false));
    } else if (!plannerOf(*pack()) && static_cast<double>(began_) + 1.0 < world.time()) {
        planner = dynamic_cast<Planner*>(pack()->find("rtf_planner", false));
    }
    if (planner && !planner->acts()) {
        world::sendSwitch(*planner, 1);
        if (target_) planner->blame(*target_, 0x10);
        if (by_) planner->ignore(*by_, 0x10);
    }
    const bool sheep = data().sheep();
    if ((world.ticks() & 3) == 0 && !sheep) tunnel();
    if (until_ <= world.time()) {
        if (auto* exploder = sheep ? dynamic_cast<Exploder*>(pack()->find("jh_Exploder", false)) : nullptr) {
            exploder->explode();
            return false;
        }
        pack()->setDamage(5);
        return false;
    }
    // The original also shortens its time when the console is behind with its steps (0x2be024)
    return true;
}

// A cleaver on its way back to the hand that has thrown it
void Torpedo::comeBack(float left) {
    physics::Frame& own = *pack()->root().body;
    Hands* hands = dynamic_cast<Hands*>(weapon_.get());
    const bool there = hands && weapon_->acts() && weapon_->pack()->damage != 4;
    const int hand = there ? hands->handOf(*pack()) : -1;
    if (hand < 0) {
        if (squareOf(own.speed.linear) <= kStill) {
            V3 way = own.speed.linear;
            physics::normalize(way);
            physics::pushToSpeed(own, {way * 32.0, cross(way, kUpwards) * 12.0}, 4);
        }
        return;
    }
    if (SoftBody* body = world.space->softBodies().bend(blade())) body->grow(kSizes[data().saw]);
    const physics::Frame& to = hands->placeOf(static_cast<size_t>(hand));
    const V3 car = to.pack->frames.front()->speed.linear, &speed = own.speed.linear;
    const V3 way = to.pose.position - own.pose.position;
    V3 whirls = cross(speed, kUpwards);
    physics::normalize(whirls);
    whirls = whirls * 16.0;
    V3 turn;
    physics::turnBetween(axisY(own.pose.turn), whirls, turn);
    double soon = (static_cast<double>(kLies) - left) * 3.0;
    if (1.0 < soon) soon = 1.0;
    const Motion push{physics::springPull(way, speed - car, f32(soon * 2.5 + 0.5), 0.5), physics::springPull(turn, own.speed.angular - whirls, 2, 1)};
    const V3 from = speed;
    physics::pushInWorld(own, push, 4);
    // Does it come within 2 of it in this step?
    const double step = world.stepLength();
    const f32 z = push.linear.z * step, x = push.linear.x * step + from.x, goesX = x * step, goesY = (push.linear.y * step + from.y) * step;
    if (wayToLine(way, {way.x - goesX, way.y - goesY, way.z - (z + from.z) * step}) <= 4) hands->catchIt(static_cast<size_t>(hand));
}

// The saw's blade turns as fast as it rolls, and comes out of its frame at the end
void Torpedo::turnBlade() {
    const physics::Frame& own = *frame->body;
    const V3 ahead = axisX(own.pose.turn), &v = own.speed.linear;
    double fast = ahead.z * v.z + ahead.y * v.y + ahead.x * v.x;  // 0x1a5c10
    const double soon = static_cast<double>(world.time()) + 0.5;
    if (!data().sheep() && fast < 9 && static_cast<double>(until_) - kRolls + kSlow < world.time() && soon < until_) until_ = static_cast<float>(soon);
    physics::MovingJoint& joint = physics::jointOf(*own.children.at(0));
    if (joint.kind() != physics::JointKind::Led) return;
    physics::JointMemory memory;
    joint.remember(memory);
    const f32* now = joint.speeds();
    V3 out{0, 0, -24};
    if (soon < until_) out = physics::springPull({-memory[0], -memory[1], -1.5 - memory[2]}, {now[0], now[1], now[2]}, 1, 1);
    if (fast < 16) fast = 16;
    else if (fast > 32) fast = 32;
    const f32 x = -now[3], y = fast - now[4];
    const std::array<f32, 6> push{out.x, out.y, out.z, x * 4.0, y * 4.0, -now[5] * 4.0};
    joint.push(push.data(), 4);
}

// Where it has rolled the ground is thrown up, with sparks
void Torpedo::tunnel() {  // 0xa97d0
    const world::Frame& own = pack()->root();
    if (!world.onAScreen(own.place().position, 128)) return;
    const Car* car = carOf(*pack());
    if (!car) return;
    const V3 up = car->ground();
    if (squareOf(up) == 0) return void(last_ = {});
    const double height = car->car.wheels[0].height - 2.0;
    V3 at = V3{height * up.x, height * up.y, height * up.z} + own.place().position;
    physics::Ray ray;
    ray.from = at + up, ray.along = -up, ray.length = 2;
    ray.meets[2] = false;
    physics::RayHit ground;
    if (!world.space->ray(ray, ground) || (ground.frame && !ground.frame->still)) return void(last_ = {});
    at = ground.point;
    const V3& speed = own.speed().linear;
    const physics::Q4 turn = physics::bringZThenX(up, speed);
    const physics::Axes axes = axesOf(turn);
    const V3 goes{world.stepLength() * static_cast<double>(speed.x), world.stepLength() * static_cast<double>(speed.y), world.stepLength() * static_cast<double>(speed.z)};
    const V3 ahead = axisX(turn);
    const f32 x = ahead.x + ahead.x + at.x, z = ahead.z + ahead.z;
    const V3 from{x + goes.x, ahead.y + ahead.y + at.y + goes.y, z + at.z + goes.z};
    std::array<V3, 12> speeds;
    const std::span<V3> all = std::span(speeds).first(caught_.empty() ? 6 : 12);
    for (V3& each : all) {
        const f32 a = any(kAnyHalf) * 20.0, b = (any(kAny) - 1.0) * 16.0, c = (any(kAnyHalf) + 0.25) * 32.0;
        each = fromAxes(axes, {a, b, c}) + speed;
    }
    burst(world, data().sparks, from, inFlight(world, all));

    // A piece of tunnel for each 1.25 since the last one
    const V3& l = last_.position;
    double next = 1;
    if (squareOf(l) != 0) {
        const double a = l.x - at.x, b = l.y - at.y, c = l.z - at.z;
        next = 1.25 / std::sqrt(c * c + b * b + a * a);
    }
    const Pose before = last_;
    const f32 per = next;
    for (f32 part = next; next <= 1; part = next) {
        const f32 high = at.z - before.position.z, wayX = (at.x - before.position.x) * part, wayY = (at.y - before.position.y) * part;
        last_ = {{wayX + before.position.x, wayY + before.position.y, high * part + before.position.z}, between(before.turn, part, turn)};
        if (const world::Ref<world::Pack> piece = world.makeBatch(data().tunnel)) {
            piece->setPlace(last_);
            piece->activate();
        }
        next = part + per;
    }
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_torpedo, rerun::funcs::TorpedoShared, rerun::funcs::Torpedo);
}
