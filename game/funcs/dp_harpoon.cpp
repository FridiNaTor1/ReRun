#include "funcs/harpoon.h"

#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/bullet_hole.h"
#include "funcs/car.h"
#include "funcs/cinder.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/switches.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/events.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

constexpr double kTip = 3.125;                  // 0x27cbcc: from its middle
constexpr double kApart = 0.75;                 // 0x27cbd8: from one thing on it to the next
const f32 kLast = kTip * -0.375;                // 0x2ba628: where the first one is
constexpr double kFast = 96;                    // 0x27cbe8

bool there(const world::Pack& pack) { return pack.active && pack.shallBeActive; }

void takeFromDriver(const world::Pack& pack) {  // 0xaf770
    if (Car* car = carOf(pack)) car->takeOver(0.5, 2, 0x0f);
}

void letFall(world::World& world, world::Object* object, int) {  // 0xaf6a0
    auto& pack = *static_cast<world::Pack*>(object);
    if (!pack.active) return;
    pack.standAside(false);
    // 0x1a9960
    physics::Frame& root = *pack.root().body;
    const double rate = world.space->softBodies().time.rate;
    const V3 linear{0, 0, 8}, angular{6, 0, 0};
    const auto way = [&](const V3& to, const V3& now) {
        return V3{(static_cast<double>(to.x) - now.x) * rate, (static_cast<double>(to.y) - now.y) * rate, (static_cast<double>(to.z) - now.z) * rate};
    };
    pushInWorld(root, {way(linear, root.speed.linear), way(angular, root.speed.angular)}, 7);
}

void breakLater(world::World& world, world::Object* object, int) {  // 0xaf700
    auto& pack = *static_cast<world::Pack*>(object);
    if (!pack.active) return;
    const f32 left = static_cast<double>(pack.life) - 0.125;
    if (left > 0) {
        pack.life = static_cast<float>(left);
        world.after(0.25, {breakLater, &pack, 0});
    } else {
        pack.setDamage(5);
    }
}

// A place of a soft body as seen from the harpoon: how far along it, and how far from it
struct Seen {
    double x, y, z, far;  // y and z in their registers
    f32 along;
};

void pushWhole(world::World& world, physics::Frame& root, const V3& linear, const V3& angular) {
    const physics::FrameData& whole = physics::wholeBody(root);
    world.space->push(root, {linear * static_cast<double>(whole.bundledMass), angular * static_cast<double>(whole.bundledInertia)});
}

}  // namespace

void HarpoonShared::load(world::Fields& f) {
    f("m1SoundAttach", attach), f("m1SoundStuck", stuck), f("m1_isBallista", ballista);
    f("m1_carCinderPid", carCinder), f("m1_selfCinderPid", ownCinder);
}

void Harpoon::hear(const world::Ref<world::Object>& sound, const V3& at) {
    if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
}

// PS2 0x267780 handles command 0x61, when the function starts running.
// A loaded javelin is already active in the world, with the function switched off.
void Harpoon::runs(bool on) {
    if (world.setup.rules.overdrive()) flight(on, 2);
}

void Harpoon::packActive(bool active) {
    if (!world.setup.rules.overdrive()) flight(active, 2.5);
}

void Harpoon::flight(bool active, double lifetime) {
    if (!active) {
        by = nullptr, weapon = nullptr;
        on_.clear();
        in_ = nullptr;
        hangs_ = {};
        struck_.clear();
    } else {
        stuck_ = false;  // online it may come back: the host still has it, and here it had already ended
        until_ = static_cast<float>(static_cast<double>(world.time()) + lifetime);
        if (ballista()) funcs::switchSlot(*pack(), 9, true);
    }
}

void Harpoon::receive(const world::Message& message, const world::Delivery& delivery) {
    if (message.kind == world::MessageKind::Damage && static_cast<const world::Damage&>(message).newState == 5) end();
    Func::receive(message, delivery);
}

physics::Answer Harpoon::contact(const physics::Contact& contact) {
    if (world.setup.rules.overdrive()) return laterContact(contact);
    const world::Delivery there = deliveryOf(contact);
    if (stuck_) return physics::isFixed(*contact.other) ? physics::Answer::Stop : physics::Answer::Go;
    if (contact.otherShape->byte(0x0f) & 0x11) return physics::Answer::Ignore;
    const world::Ref<world::Pack> top = there.from->pack->rootPack();
    if (top->find("dp_harpoon")) return physics::Answer::Stop;
    if (std::any_of(on_.begin(), on_.end(), [&](const auto& one) { return one.get() == top.get(); })) return physics::Answer::Stop;

    const physics::Frame& root = *top->root().body;
    const physics::JointKind joint = physics::jointOf(root).kind();
    if (((root.data->flags & physics::kMayBend) || top->driven) && (joint == physics::JointKind::Free || joint == physics::JointKind::FreePoint)) {
        impale(*top, contact, there);
        return physics::Answer::Stop;
    }
    for (world::Pack* one = there.from->pack.get(); one; one = one->holder())
        if (one->shared->brittle) {
            one->hurt(one->root(), 1, pack()->rootPack(), nullptr, there.place.position, contact.normal);
            return physics::Answer::Ignore;
        }
    if (joint == physics::JointKind::Rigid) stick(*top, contact, there);
    else until_ = 0;
    return physics::Answer::Stop;
}

bool Harpoon::burn(const std::string& batch) {
    const world::Ref<world::Pack> cinder = world.makeBatch(batch);
    if (!cinder) return false;
    world::Pack& own = *pack()->rootPack();
    ignite(own, *cinder, nullptr, nullptr, pointBack(own.root().place(), worldPoint()), false, 0);
    return true;
}

void Harpoon::impale(world::Pack& whom, const physics::Contact& contact, const world::Delivery& there) {
    const HarpoonShared& s = data();
    on_.emplace_back(&whom);
    if (whom.driven) {
        takeFromDriver(whom);
        whom.shock(0.25f, by.get(), weapon.get(), s.ballista ? 0x12 : 10);
        uint32_t& cues = whom.notes.get<world::DriverCues>().bits;
        cues |= world::DriverCues::kHelpless | world::DriverCues::kThreatened;
        cues = (cues & ~0x100u) | 0x200;  // of kFellBack
        world.shakePad(&whom, 0.9f, 0.9f, 0.25f, 10);
    }
    physics::Pose place = whom.root().place();
    const V3 way = axisX(frame->place().turn);
    V3 at = pointBack(place, contact.otherPoint);
    physics::Box box;
    if (whom.kind() == 6) {
        V3 x = axisX(place.turn);
        const f32 same = way.x * x.x + way.z * x.z + way.y * x.y;
        if (std::abs(static_cast<double>(same)) > 0.5) {  // a car goes on it across
            const V3 up = axisZ(place.turn);
            const f32 back = way.x * same, down = same * way.z * 0.75;
            x = {x.x - back * 0.75, x.y - same * way.y * 0.75, static_cast<double>(x.z) - down};
            place.turn = bringXY(x, up);
        }
        const auto shape = world.space->softBodies().shape(*whom.root().body);
        box = {shape->centre, shape->half};
    } else {
        box = boxAtRest(whom);
    }
    const double most = std::max({static_cast<double>(box.half.x), static_cast<double>(box.half.y), static_cast<double>(box.half.z)}) * 0.875;
    for (int i = 0; i < 3; i++) box.half[i] = std::max(box.half[i] - most, 0.0);

    // As deep in it as its middle
    const V3 normal = rotateBack(place.turn, contact.normal);
    const V3& c = box.centre;
    const double deep = (static_cast<double>(c.x) - at.x) * normal.x + (static_cast<double>(c.z) - at.z) * normal.z + (static_cast<double>(c.y) - at.y) * normal.y;
    at = {normal.x * deep + at.x, normal.y * deep + at.y, normal.z * deep + at.z};
    for (int i = 0; i < 3; i++) {
        const double high = static_cast<double>(c[i]) + box.half[i], low = static_cast<double>(c[i]) - box.half[i];
        if (high < at[i]) at[i] = high;
        if (low > at[i]) at[i] = low;
    }
    const V3 now = point(place, at);
    const V3 tip = way * (static_cast<double>(on_.size() - 1) * kApart + kLast) + frame->place().position;
    world.raise({4, pack(), &whom.root(), there, 0});
    V3& p = place.position;
    p = {static_cast<double>(tip.x) - now.x + p.x, static_cast<double>(tip.y) - now.y + p.y, static_cast<double>(tip.z) - now.z + p.z};
    const physics::Pose& own = frame->place();
    whom.attachLater(*frame, {pointBack(own, place.position), turnFromTo(own.turn, place.turn)});

    if (s.ballista && (whom.kind() == 6 || world::marked<world::CanBurn>(whom.notes))) {
        const V3 from = pointBack(pack()->rootPack()->root().place(), worldPoint());
        if (const world::Ref<world::Pack> cinder = world.makeBatch(s.carCinder)) ignite(whom, *cinder, by.get(), weapon.get(), from, false, 10);
    }
    hear(s.attach, tip);
    if (s.ballista) burn(s.ownCinder);
}

void Harpoon::stick(world::Pack& in, const physics::Contact& contact, const world::Delivery& there) {
    const HarpoonShared& s = data();
    const V3 way = axisX(frame->place().turn);
    const V3& own = frame->place().position;
    const f32 x = way.x * kTip, y = way.y * kTip;
    auto met = meetAt(world, in.root(), {static_cast<double>(x) + own.x, static_cast<double>(y) + own.y, way.z * kTip + own.z}, way);
    if (!met) met = meetAt(world, in.root(), contact.otherPoint, -contact.normal);
    if (!met) met = meetAt(world, in.root(), contact.otherPoint, way);
    if (!met) {
        const physics::Pose& hit = there.from->place();
        met = MetPlace{there.from, {pointBack(hit, contact.otherPoint), physics::along(rotateBack(hit.turn, contact.normal))}};
    }
    stuck_ = true;
    if (s.ballista) {
        if (burn(s.ownCinder)) funcs::switchSlot(*pack(), 9, false);
        until_ = static_cast<float>(static_cast<double>(world.time()) + 8.0);
    } else {
        until_ = static_cast<float>(static_cast<double>(world.time()) + 2.5);
    }
    in_ = met->frame;
    normal_ = -axisX(met->at.turn);
    const double off = s.ballista ? 1.25 : 0.75;
    const f32 offY = off * normal_.y, offZ = off * normal_.z;
    const V3& at = met->at.position;
    point_ = {off * normal_.x + at.x, static_cast<double>(offY) + at.y, static_cast<double>(offZ) + at.z};
    const physics::Q4& turn = in_->place().turn;
    if (V3 v = rotate(turn, normal_); v.z > 0) {  // it never points up
        v.z = 0;
        normal_ = rotateBack(turn, v);
        normalize(normal_);
    }
    world.raise({4, pack(), &in.root(), there, 0});
    // Not steeper in it than 30 degrees from where it came
    const V3 w = rotateBack(turn, way);
    if (const f32 same = normal_.z * w.z + normal_.y * w.y + w.x * normal_.x; same < 0.5) {
        if (same < -0.75) {
            normal_ = w;
        } else {
            const double k = std::sqrt(1.0 - same * same) * static_cast<double>(0.5773f) - same;
            const f32 y2 = w.y * k, z2 = w.z * k;
            normal_ = {w.x * k + normal_.x, static_cast<double>(y2) + normal_.y, static_cast<double>(z2) + normal_.z};
            normalize(normal_);
        }
    }
    hear(s.stuck, there.place.position);
    V3 swing = cross(way, rotate(turn, normal_));
    normalize(swing);
    // 0x1a59d0
    world.space->wake(*pack()->rootPack()->body);
    frame->body->joint->setSpeed({frame->speed().linear, swing * 8.0});

    if (on_.empty()) return;
    for (const auto& one : on_) world.shakePad(one.get(), 0.7f, 0.7f, 0.25f, 8);
    for (size_t i = on_.size(); i-- > 0;)
        if (on_[i]->kind() == 10) {
            const world::Ref<world::Pack> one = on_[i];
            one->standAside(false);
            one->detachLater(false);
            on_.erase(std::find_if(on_.begin(), on_.end(), [&](const auto& other) { return other.get() == one.get(); }));
        }
}

// Bends what hangs on it: thin about its shaft, and drawn back by what pushes it
void Harpoon::carry() {
    const physics::Pose& own = pack()->root().place();
    for (size_t i = on_.size(); i-- > 0;) {
        const world::Ref<world::Pack> one = on_[i];
        if (!there(*one)) {
            on_.erase(std::find_if(on_.begin(), on_.end(), [&](const auto& other) { return other.get() == one.get(); }));
            continue;
        }
        takeFromDriver(*one);
        if (world::Camera* camera = world.cameraOf(one.get())) camera->standStill(2);
        world::Frame& root = one->root();
        physics::SoftBody* body = world.space->softBodies().bend(*root.body);
        if (!body) continue;
        physics::SoftPoints points = body->rest(body->form());  // 0x19a730
        const V3 way = axisX(own.turn);
        const double off = static_cast<double>(i) * kApart + kLast;
        const f32 offY = way.y * off, offZ = way.z * off;
        const V3 c = pointBack(root.place(), {way.x * off + own.position.x, static_cast<double>(offY) + own.position.y, static_cast<double>(offZ) + own.position.z});
        const V3 a = rotateBack(root.place().turn, way);
        if (body->priority >= 4) continue;

        V3 pushed;
        if (stuck_) {
            const V3 gravity = world.gravity(), pull{static_cast<double>(gravity.x) + gravity.x, static_cast<double>(gravity.y) + gravity.y, static_cast<double>(gravity.z) + gravity.z};
            const V3 now = root.body->joint->acceleration().linear;
            pushed = {(static_cast<double>(pull.x) - now.x) * 0.015625, (static_cast<double>(pull.y) - now.y) * 0.015625, (static_cast<double>(pull.z) - now.z) * 0.015625};
            limitLength(pushed, 0.75);
            pushed = rotateBack(root.place().turn, pushed);
        }
        for (V3& p : points.at) {
            const double dx = static_cast<double>(p.x) - c.x, dy = static_cast<double>(p.y) - c.y;
            const double whole = static_cast<double>(p.z) - c.z;
            const f32 dz = whole;
            const f32 along = a.z * (stuck_ ? whole : static_cast<double>(dz)) + a.y * dy + a.x * dx;
            const f32 sideY = a.y * along, sideZ = a.z * along;
            const f32 x = dx - a.x * along;
            const double z = static_cast<double>(dz) - sideZ;
            if (!stuck_) {
                const f32 y = dy - sideY;
                const double k = along * 0.25 - std::sqrt(x * x + y * y + z * z) * 0.5;
                const f32 kx = a.x * k, ky = a.y * k, kz = a.z * k;
                p = {static_cast<double>(kx) + x, static_cast<double>(ky) + y, static_cast<double>(kz) + z};
            } else {
                const double y = dy - sideY;
                const double far = std::sqrt(x * x + y * y + z * z), half = along * 0.5;
                const V3 back = pushed * far, thin = a * half;
                const f32 y2 = y;
                const f32 sumX = static_cast<double>(x) + thin.x, sumY = static_cast<double>(y2) + thin.y;
                p = {static_cast<double>(sumX) + back.x, static_cast<double>(sumY) + back.y, z + thin.z + back.z};
            }
        }
        if (const auto* shrunk = one->notes.find<IsShrunk>(); shrunk && shrunk->on)
            for (V3& p : points.at) {
                const f32 z = static_cast<double>(p.z) - c.z, x = (static_cast<double>(p.x) - c.x) * 0.625, y = (static_cast<double>(p.y) - c.y) * 0.625;
                p = {static_cast<double>(x) + c.x, static_cast<double>(y) + c.y, z * 0.625 + c.z};
            }
        body->pullTo(points, 16, 1);
    }
}

void Harpoon::step() {
    if (world.setup.rules.overdrive()) return laterStep();
    carry();
    if (world.time() > until_ || (stuck_ && !(in_->body && in_->body->active))) return end();
    physics::Frame& root = *pack()->root().body;
    const V3 speed = root.speed.linear, turns = root.speed.angular;
    if (!stuck_) {  // faster and faster
        const physics::Q4 to = physics::along(speed);
        const V3 turning = axisAngle(turnOver(root.pose.turn, to)), x = axisX(to);
        V3 push;
        if (speed.z * x.z + speed.y * x.y + x.x * speed.x < kFast) {
            const f32 z = kFast * x.z;
            push = {kFast * x.x - speed.x, kFast * x.y - speed.y, static_cast<double>(z) - speed.z};
        }
        push -= world.gravity();
        return pushWhole(world, root, push, physics::springPull(turning, turns, 8, 1));
    }
    const double step = world.stepLength(), rate = world.space->softBodies().time.rate;
    const V3 turning = axisAngle(turnOver(root.pose.turn, physics::along(rotate(in_->place().turn, normal_))));
    const V3 angular = physics::springPull(turning, turns, 3, 0);
    // Where it will be turned to, and where its hole will be then
    physics::Q4 next = root.pose.turn;
    const f32 z = angular.z * step, x = angular.x * step + turns.x;
    turnBy(next, {x * step, (angular.y * step + turns.y) * step, (static_cast<double>(z) + turns.z) * step});
    V3 hole = softPoint(*in_->body, point_);
    const V3 moves = speedAt(*in_->body, hole);
    const f32 up = step * moves.z;
    hole = {step * moves.x + hole.x, step * moves.y + hole.y, static_cast<double>(up) + hole.z};
    const V3 ahead = axisX(next), &from = root.pose.position;
    const f32 tipZ = kTip * ahead.z, tipX = hole.x - kTip * ahead.x;
    const f32 wayX = static_cast<double>(tipX) - from.x, wayY = hole.y - kTip * ahead.y - from.y;
    const f32 fastY = wayY * rate, fastZ = (static_cast<double>(hole.z) - tipZ - from.z) * rate;
    const f32 moreY = static_cast<double>(fastY) - speed.y, moreZ = static_cast<double>(fastZ) - speed.z;
    pushWhole(world, root, {(wayX * rate - speed.x) * rate, moreY * rate, moreZ * rate}, angular);
}

void Harpoon::end() {
    if (world.setup.rules.overdrive()) return laterEnd();
    const std::vector<world::Ref<world::Pack>> all = std::exchange(on_, {});
    bool car = false;
    for (const auto& one : all) {
        if (!there(*one)) continue;
        if (one->kind() == 8 || one->kind() == 10) {
            one->detachLater(false);
            world.after(0.015625, {letFall, one.get(), 0});
            continue;
        }
        if (ballista()) continue;
        if (one->kind() == 6) {
            car = true;
            if (auto* custom = dynamic_cast<CustomCar*>(one->find("dp_CustomCar"))) custom->crushed();
            one->returnDelay = 1.0f;
        }
        one->setDamage(5, by.get(), weapon.get(), 5);
    }
    world::Pack& own = *pack();
    if (own.damage == 5) return;
    if (car) {
        own.hurt(own.root(), 1, nullptr, nullptr, own.root().place().position, {0, 0, 1});  // 0x2c9d90
    } else {
        breakLater(world, &own, 0);
        world::sendSwitch(*this, 0);
    }
}

void Harpoon::drop() {
    Func::drop();
    by = nullptr, weapon = nullptr, in_ = nullptr;
    on_.clear(), struck_.clear();
}

void Harpoon::state(world::StateHash& h) const {
    Func::state(h);
    h.add(by), h.add(weapon), h.add(stuck_), h.add(point_), h.add(normal_), h.add(until_), h.add(in_);
    for (const auto& one : on_) h.add(one);
    for (const auto& one : struck_) h.add(one);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_harpoon, rerun::funcs::HarpoonShared, rerun::funcs::Harpoon);
}
