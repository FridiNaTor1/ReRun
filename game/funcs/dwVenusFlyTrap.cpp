// The fly trap of the jungle: a stem that sways, and a head on it that turns to what comes near, snaps shut on it, and chews. The two joints of the
// stem are points with a spring to where they shall be and two stiff ways between them; the stem's soft body follows them. In the later versions
// (PS2 0x2a7600) it looks farther, dances to the music, and throws out what it has bitten.
#include "funcs/fly_trap.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "funcs/arena.h"
#include "funcs/kill_commentary.h"
#include "funcs/car.h"
#include "funcs/walker.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;
using world::Pack;

namespace {

constexpr physics::SoftForm kStem{0, physics::SoftForm::Curved};

double squaredWay(const V3& from, const V3& to) {
    const double x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
    return z * z + y * y + x * x;
}

// Between two of the points: keeps them `length` apart. Gives the push along the way from `a` to `b`
struct Rod {
    f32 x;
    double y, z;  // the way, 1 long
    double push;
};
Rod rod(double x, double y, f32 z, double vx, double vy, double vz, float length) {
    const f32 far = std::sqrt(x * x + y * y + z * z);
    const f32 by = 1.0 / (far + 0.0009765625);
    Rod out{x * by, y * by, z * by, 0};
    out.push = ((length - far) * 4.0 - (vz * out.z + vy * out.y + vx * out.x)) * 0.125;
    return out;
}

void bounce(V3& at, V3& speed, double seconds) {  // off the plane under its root
    if (speed.z < 0 && seconds * speed.z + at.z < 0) speed.z = speed.z * -0.5;
}
void add(V3& to, double times, const V3& by) {
    const f32 z = times * by.z;
    to = {times * by.x + to.x, times * by.y + to.y, z + to.z};
}

}  // namespace

void FlyTrap::load(world::Fields&) { address = id * 0x78; }

void FlyTrap::Shared::load(world::Fields& f) { f("soundChomp", chomp), f("soundMove", moves); }

void FlyTrap::loaded() {
    if (auto* says = dynamic_cast<KillCommentary*>(pack()->find("dwKillCommentary", false))) says->setLines({8});
}

void FlyTrap::drop() { held_ = {}, Func::drop(); }

void FlyTrap::state(world::StateHash& h) const {
    Func::state(h);
    h.add(static_cast<uint32_t>(doing_)), h.add(when_), h.add(held_), h.add(goal_);
    h.add(middle_), h.add(head_), h.add(middleSpeed_), h.add(headSpeed_), h.add(wakefulness_), h.add(limpUntil_);
}

physics::Answer FlyTrap::contact(const physics::Contact& c) {  // 0x53030
    if (c.speed > 4.0 && (doing_ == Doing::Sways || doing_ == Doing::Aims)) {
        const physics::FrameData& data = *frame->body->body;
        const V3 &centre = world.space->softBodies().shape(*frame->body)->centre, &half = world.space->softBodies().shape(*frame->body)->half;
        const f32 kick = std::min(f32(static_cast<double>(data.inverseMass) * physics::wholeBody(*c.other).bundledMass * c.speed * 4.0).value(), 128.0f);
        wakefulness_ = (16.0 - wakefulness_) * 0.5 + wakefulness_;
        f32 up = physics::pointBack(frame->place(), c.point).x - centre.x;
        up = up <= 0.0 ? 0.0 : up >= half.x ? 1.0 : up / half.x;
        blow(physics::rotateBack(frame->place().turn, c.normal), up * kick, (1.0 - up) * kick);
    }
    return Func::contact(c);
}

void FlyTrap::blow(const V3& way, double head, double middle) {
    const auto by = [&](V3& speed, double much) {
        const f32 y = way.y * much, z = way.z * much;
        speed = {way.x * much + speed.x, y + speed.y, z + speed.z};
    };
    by(headSpeed_, head), by(middleSpeed_, middle);
    limpUntil_ = static_cast<double>(world.time()) + 0.125;
}

void FlyTrap::receive(const world::Message& message, const world::Delivery& delivery) {
    if (message.kind == world::MessageKind::Force) {
        const double once = static_cast<double>(world.stepLength()) * frame->body->body->inverseMass;
        const f32 by = once + once;
        const V3 way = physics::rotateBack(frame->place().turn, static_cast<const world::Force&>(message).force);
        const double x = by * way.x, y = by * way.y;
        const f32 z = by * way.z;
        wakefulness_ = (16.0 - wakefulness_) * 0.5 + wakefulness_;
        const f32 most = z * 0.75, quarter = x * 0.25;
        headSpeed_ = {x * 0.75 + headSpeed_.x, y * 0.75 + headSpeed_.y, most + headSpeed_.z};
        middleSpeed_ = {quarter + middleSpeed_.x, y * 0.25 + middleSpeed_.y, z * 0.25 + middleSpeed_.z};
        limpUntil_ = static_cast<double>(world.time()) + 0.125;
    }
    Func::receive(message, delivery);
}

Pack* FlyTrap::prey(const V3& mouth, float within) const {  // 0x53610
    const physics::Pose& at = frame->place();
    const V3 ahead = physics::axisX(at.turn);
    const f32 plane = 6.0 - (at.position.z * ahead.z + at.position.y * ahead.y + ahead.x * at.position.x);
    f32 least = static_cast<double>(within) * within;
    Pack* best = nullptr;
    for (const world::Ref<Pack>& pack : world.active) {
        if (pack->body->contactClass != 2 || (pack->kind() == 8 && !world.setup.rules.overdrive())) continue;  // PS2 0x2a7470: walkers, too
        const V3& p = pack->root().place().position;
        const double far = squaredWay(p, mouth);
        if (!(far < least) || p.z * ahead.z + p.y * ahead.y + p.x * ahead.x + plane < 0) continue;
        if (physics::jointOf(*pack->root().body).kind() != physics::JointKind::Free) continue;
        best = pack.get(), least = far;
    }
    return best;
}

void FlyTrap::bite() {
    if (shielded(*held_)) return;
    Func* weapon = pack()->find("dwKillCommentary", false);
    const V3 way = physics::axisX(frame->body->children.front()->pose.turn);
    if (held_->kind() == 6) {
        if (auto* custom = dynamic_cast<CustomCar*>(held_->find("dp_CustomCar", false))) custom->crushed(way * 40.0);
        held_->setDamage(5, nullptr, weapon, 8);
    } else {
        held_->hurt(held_->root(), 1, nullptr, weapon, held_->root().place().position, way);
    }
}

// PS2 0x2a7600: in an arc to where the head looks, and hurt
void FlyTrap::throwOut(const V3& mouth) {
    V3 way = physics::axisX(frame->body->children.front()->pose.turn);
    way.z = std::max(way.z, f32(0));
    physics::normalize(way);
    Pack& prey = *held_;
    funcs::throwOver(prey, way, 1, 0.5);
    impact(prey, {0x1.999998p-1, 8, nullptr, pack()->find("dwKillCommentary", false), false, false, physics::Pose{mouth, {}}}, way, 1, 0);
    world.space->ignore(*prey.body, *pack()->body, 1);
}

FlyTrap::Aim FlyTrap::choose() {
    const Shared& s = static_cast<const Shared&>(*shared);
    const physics::Pose& at = frame->place();
    const auto shape = world.space->softBodies().shape(*frame->body);
    const float length = shape->half.x.value(), twice = f32(static_cast<double>(length) + length).value();
    const float base = f32(shape->centre.x - length).value();
    const uint32_t ticks = world.ticks();
    const float now = world.time();

    Aim aim;
    aim.length = length, aim.base = base;
    aim.middle.x = static_cast<double>(base) + length, aim.head.x = static_cast<double>(base) + twice;
    const V3 mouth = physics::point(at, {aim.middle.x, 0, 0});
    const bool later = world.setup.rules.overdrive();
    const float reach = f32((later ? doing_ == Doing::Sways ? 40.0 : 50.0 : doing_ == Doing::Sways ? 28.0 : 36.0) * wakefulness_).value();
    const f32 near = (length - 0.5) * (length - 0.5);
    // Not all of them at once: the original goes by where in the memory each one lies
    const bool calms = ((ticks + (address >> 6) * 4) & 0x7f) == 0;

    if (now < limpUntil_) {
        aim.frequency = 0.5, aim.damping = 0;
        return aim;
    }
    for (;;) {
        if (doing_ == Doing::Sways) {
            if (calms) wakefulness_ = (1.0 - wakefulness_) * 0.375 + wakefulness_;
            aim.frequency = 0.75, aim.damping = 1.125;
            if (!prey(mouth, reach)) return aim;
            when_ = now + static_cast<double>(0.325f);
            doing_ = Doing::Aims;
            if (s.moves) world.hear(*this, {&static_cast<const world::Resource&>(*s.moves).data, at.position, {}, false});
            continue;
        }
        if (doing_ == Doing::Aims) {
            Pack* one = prey(mouth, reach);
            if (!one) {
                doing_ = Doing::Sways;
                continue;
            }
            const world::Frame& root = one->root();
            const V3 &p = root.place().position, &v = root.speed().linear;
            const f32 y = v.y * static_cast<double>(0.15f), z = v.z * static_cast<double>(0.15f);
            goal_ = {v.x * static_cast<double>(0.15f) + p.x, y + p.y, z + p.z};
            if (now >= when_ && squaredWay(mouth, goal_) <= near) {
                doing_ = Doing::Snaps;
                when_ = now + static_cast<double>(0.15f);
                held_ = one;
                pack()->standAside(true);
                continue;
            }
            if (calms) wakefulness_ = (0.25 - wakefulness_) * 0.375 + wakefulness_;
            if (later) followLater(aim);
            else follow(aim);
            return aim;
        }
        break;
    }

    // Snaps, or chews
    if (held_ && held_->gone()) held_ = {};
    bool caught = false;
    const V3 mouthNow = physics::point(at, head_);
    if (held_ && held_->active) {
        const double left = std::max(static_cast<double>(when_) - now, 0.0);
        const world::Frame& root = held_->root();
        const V3 &p = root.place().position, &v = root.speed().linear;
        const f32 x = left * v.x, y = left * v.y;
        goal_ = {x + p.x, y + p.y, left * v.z + p.z};
        const double dx = p.x - mouthNow.x, dy = p.y - mouthNow.y;
        caught = dx * dx + dy * dy <= (later ? 9.0 : 4.0);
    } else {
        held_ = {};
    }
    const V3 there = physics::pointBack(at, goal_);
    const f32 ahead = there.x - base;
    const f32 far = std::sqrt(there.z * there.z + there.y * there.y + ahead * ahead);
    const double bow = far < twice ? std::sqrt(static_cast<double>(twice) * twice - far * far) * 0.5 : 0;
    aim.moves = true, aim.damping = 1;
    aim.middle = {ahead * 0.5 + base, there.y * 0.5, f32(there.z * 0.5) + bow};
    aim.head = {ahead + base, there.y, there.z};
    if (doing_ == Doing::Chews) {
        aim.open = (static_cast<double>(now) - when_ + static_cast<double>(1.15f));
        aim.frequency = 1;
        aim.head.z = (ticks >> 4 & 1) * 0.5 + there.z;
    } else {
        aim.open = (static_cast<double>(now) - when_ + static_cast<double>(0.15f));
        aim.frequency = 8;
        if (world::Camera* camera = world.cameraOf(held_.get())) camera->standStill(2);
    }
    if (now <= when_ && !caught) return aim;
    if (caught && later) throwOut(mouthNow);
    else if (caught) bite();
    held_ = {};
    if (doing_ == Doing::Chews) {
        doing_ = Doing::Sways;
        return aim;
    }
    if (s.chomp) world.hear(*this, {&static_cast<const world::Resource&>(*s.chomp).data, frame->body->children.front()->pose.position, {}, false});
    pack()->standAside(false);
    doing_ = Doing::Chews;
    middleSpeed_ = headSpeed_ = {};
    when_ = (caught ? 1.0 : 0.5) + now;
    return aim;
}

void FlyTrap::follow(Aim& aim) {  // 0x53a4e: the head turns to it, and nods
    const float length = aim.length;
    const f32 middle = length * 0.25 + aim.base, height = length * 0.875;
    const V3 there = physics::pointBack(frame->place(), goal_);
    V3 way(there.x - middle, there.y, there.z - height);
    physics::normalize(way);
    const f32 side = way.y * length, up = way.z * length, high = up + height;
    aim.moves = true, aim.frequency = 3, aim.damping = 1;
    const uint32_t beat = (static_cast<uint32_t>(static_cast<int32_t>(address) >> 2) + world.ticks()) & 0xfff;
    if (beat < 0x100) aim.roll = std::clamp(physics::sine(beat * 0.00390625 * static_cast<double>(2 * std::numbers::pi_v<float>)), -0.5, 0.5) * 0.25;
    const f32 t = (beat & 0xff) * 0.00390625;
    const double rest = 1.0 - t;
    const double nod = t * -0.25 * t * t + rest * -0.25 * rest * rest + rest * t * t * 3.0 * 0.5;  // 0x4e1b0
    aim.middle = {middle, 0, height + nod};
    aim.head = {way.x * length + middle, side, high + nod};
}

// PS2 0x2a7600, where it aims: bows its head from side to side with every other beat, and down with the pulse
void FlyTrap::followLater(Aim& aim) {
    const f32 length = aim.length, middle = length * 0.25 + aim.base, height = length * 0.875;
    const V3 there = physics::pointBack(frame->place(), goal_);
    V3 way(there.x - middle, there.y, std::max(there.z, f32(0.5)) - height);
    physics::normalize(way);
    aim.moves = true, aim.frequency = 3, aim.damping = 1, aim.stiff = 6;
    const bool left = (static_cast<int>(world.beat.count() + 0.75) + 1) & 2;
    aim.roll = left ? -0.0625 : 0.0625;
    aim.middle = {middle, 0, height};
    aim.head = {way.x * length + middle, way.y * length + (left ? 0.5 : -0.5), way.z * length + height + (world.beat.pulse() ? -2.0 : 1.0)};
}

void FlyTrap::step() {  // 0x53710
    physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
    const Aim aim = choose();
    pack()->setSignal(1, aim.open.value());
    if (!body) return;  // no pack of the disc
    if (body->priority <= 4) body->priority = 4, body->setSpring(aim.stiff, 1);

    const double seconds = world.stepLength();
    add(middleSpeed_, seconds, physics::springPull(aim.middle - middle_, middleSpeed_, aim.frequency, aim.damping));
    add(headSpeed_, seconds, physics::springPull(aim.head - head_, headSpeed_, aim.frequency, aim.damping));
    {
        V3& v = middleSpeed_;
        const Rod r = rod(middle_.x - aim.base, middle_.y, middle_.z, v.x, v.y, v.z, aim.length);
        const f32 x = r.x * r.push, y = r.y * r.push;
        v = {x + v.x, y + v.y, r.z * r.push + v.z};
    }
    {
        V3 &a = middleSpeed_, &b = headSpeed_;
        const Rod r = rod(head_.x - middle_.x, head_.y - middle_.y, head_.z - middle_.z, b.x - a.x, b.y - a.y, b.z - a.z, aim.length);
        const f32 push = r.push, x = r.x * push, y = push * r.y;
        const double z = push * r.z;
        const f32 half = z * 0.5;
        b = {x * 0.5 + b.x, y * 0.5 + b.y, half + b.z};
        a = {a.x - x, a.y - y, a.z - z};
    }
    bounce(middle_, middleSpeed_, seconds), bounce(head_, headSpeed_, seconds);
    add(middle_, seconds, middleSpeed_), add(head_, seconds, headSpeed_);

    if (aim.moves || squaredWay(aim.middle, middle_) + squaredWay(aim.head, head_) > 0.0625) bend(*body, aim);
    turnHead(aim);
}

void FlyTrap::bend(physics::SoftBody& body, const Aim& aim) {
    const physics::SoftPoints rest = body.rest(kStem);
    physics::SoftPoints by{kStem, std::vector<V3>(rest.at.size())};
    const V3 root(aim.base, 0, 0);
    const std::array<physics::Pose, 2> halves{physics::Pose{root, physics::bringX(middle_ - root)}, physics::Pose{head_, physics::bringX(head_ - middle_)}};
    {
        const f32 z = middle_.z * 0.5, x = aim.base * 0.25 + middle_.x * 0.5, far = head_.z * 0.25;
        const f32 px = x + head_.x * 0.25, py = middle_.y * 0.5 + head_.y * 0.25;
        by.at[3] = {px - rest.at[3].x, py - rest.at[3].y, z + far - rest.at[3].z};
    }
    for (size_t i = 0; i < 2; i++) {
        const V3& at = halves[i].position;
        const V3 off(at.x - rest.at[i * 4].x, at.y, at.z);
        for (size_t k = 0; k < 3; k++) {
            const V3& r = rest.at[i * 4 + k];
            const V3 p = physics::rotate(halves[i].turn, {0, r.y, r.z});
            const f32 y = p.y + off.y, z = p.z + off.z;
            by.at[i * 4 + k] = {p.x + off.x, y - r.y, z - r.z};
        }
    }
    body.push(by, f32(body.spring.way / (physics::kStepRate - body.spring.speed)));
}

void FlyTrap::turnHead(const Aim& aim) {
    physics::Frame& child = *frame->body->children.front();
    physics::MovingJoint& joint = physics::jointOf(child);
    if (joint.kind() != physics::JointKind::Ball) return;
    physics::Q4 to = physics::along(physics::rotate(frame->place().turn, head_ - middle_));
    physics::turnAbout(to, 0, aim.roll);
    const f32* s = joint.speeds();
    const V3 pull = physics::springPull(physics::axisAngle(physics::turnFromTo(child.pose.turn, to)), {s[0], s[1], s[2]}, aim.stiff, 1);
    joint.push(&pull.x, 4);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwVenusFlyTrap, rerun::funcs::FlyTrap::Shared, rerun::funcs::FlyTrap);
}
