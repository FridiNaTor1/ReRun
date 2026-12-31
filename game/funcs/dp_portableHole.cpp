// A portable hole: thrown ahead, it lies down on the ground and swallows the first car that comes over it
#include <algorithm>
#include <cmath>
#include <vector>

#include "funcs/bullet_hole.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/pull.h"
#include "funcs/thrown.h"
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
using physics::SoftForm;
using physics::SoftPoints;
using physics::V3;

constexpr V3 kUpwards{0, 0, 1};      // 0x2c9d90
constexpr size_t kMostHoles = 16;    // 0xad9f0; however many play
constexpr float kLies = 59;          // seconds
constexpr float kAhead = 32, kRises = 4;  // 0x27516c, 0x274e3c: how fast it is thrown
constexpr float kAbove = 3;          // 0x27cb30: where a car waits to be swallowed
constexpr float kWhirl = 24;         // 0x27cb38

struct HoleShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float rest = 0.25f;                                                        // +34: nobody reads it
    float pullTime = 1;                                                        // +38
    world::MessageList started, stopped, bounced, landed, drawnIn, swallowed;  // +3c to +50: nobody sends the second and third
    void load(world::Fields& f) override {
        f("m1_restSpeed", rest), f("m1_pullTime", pullTime), f("m1_startMsgs", started), f("m1_stopMsgs", stopped), f("m1_bounceMsgs", bounced);
        f("m1_landMsgs", landed), f("m1_pullCarMsgs", drawnIn), f("m1_killCarMsgs", swallowed);
        stepList = 1, contactOrder = 1;  // 0xad200
    }
    void drop() override {
        for (world::MessageList* list : {&started, &stopped, &bounced, &landed, &drawnIn, &swallowed}) list->clear();
        SharedFunc::drop();
    }
};

// Those that have been thrown and are not going away yet, the oldest first (0x28ecac)
struct Holes final : world::Note {
    std::vector<world::Weak<world::Func>> all;
    void state(world::StateHash& h) const override { h.add(all); }
};

class PortableHole final : public world::Func, public Thrown {
public:
    using Func::Func;

    void load(world::Fields& f) override {
        f("m0_startMsgs", started_), f("m0_stopMsgs", stopped_), f("m0_bounceMsgs", bounced_), f("m0_landMsgs", landed_), f("m0_pullCarMsgs", drawnIn_);
        f("m0_killCarMsgs", swallowed_);
    }

    void packActive(bool active) override {  // 0xacc50
        if (active) {
            linksChanged();
            return;
        }
        by_ = {}, weapon_ = {};
        if (victim_) finish();
        leaveList();
    }
    // In a hand it hangs down like a flag, half as large. Let go of it is a plate that swings to its size, else the flag would go on
    // bending it where it lies (0xacc50, PS2 0x26dc50)
    void linksChanged() override {
        world::Func* flag = nullptr;
        for (const auto& func : pack()->funcs)
            if (dynamic_cast<world::Cloth*>(func.get())) {
                flag = func.get();
                break;
            }
        if (!pack()->isRoot()) {
            pack()->standAside(true);
            if (!flag) return;
            world::sendSwitch(*flag, 1);
            dynamic_cast<world::Cloth*>(flag)->setSize(0.5f);
            return world.space->softBodies().force(*frame->body).scale({0.5, 0.5, 0.5});
        }
        pack()->standAside(false);
        pack()->notes.get<world::CanSink>().on = true;
        if (flag) {
            world::sendSwitch(*flag, 0);
            SoftBody& body = world.space->softBodies().force(*pack()->root().body);
            swell(body, 8, 4, 1);
            if (!body.moving()) body.setMoving(true);
        }
        if (by_) world.space->ignore(*pack()->body, *by_->body, 3);
    }

    void thrown(world::Pack*, world::Pack& by, world::Object& weapon) override {  // from 0x9bc40
        by_ = &by, weapon_ = &weapon;
        world::sendSwitch(*this, 1);
    }

    void flying(world::Pack& by, world::Object* weapon) override {
        by_ = &by, weapon_ = weapon;
        world.space->ignore(*pack()->body, *by.body, 3);
        if (state_ == Held) leave(true);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xad300
        if (message.kind == world::MessageKind::SetSwitch && static_cast<const world::SetSwitch&>(message).value == 1 && state_ == Held) leave(world.setup.rules.overdrive());
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override;
    void step() override;

    void drop() override {
        for (world::MessageList* list : {&started_, &stopped_, &bounced_, &landed_, &drawnIn_, &swallowed_}) list->clear();
        by_ = {}, victim_ = {}, weapon_ = {};
        Func::drop();
    }
    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(since_), h.add(state_), h.add(place_.position), h.add(place_.turn), h.add(by_), h.add(weapon_), h.add(victim_);
    }

private:
    enum State : uint8_t { Held, Leaves, Flies, Lands, Lies, DrawsIn, Swallows, Shrinks };

    HoleShared& data() const { return static_cast<HoleShared&>(*shared); }
    void leave(bool flies) {  // the hand; `flies`: with the speed that it has
        auto& all = world.notes.get<Holes>().all;
        all.emplace_back(this);
        if (all.size() > kMostHoles) {
            const world::Ref<PortableHole> oldest = static_cast<PortableHole*>(all.front().get());
            world.forget(oldest.get(), ends);
            oldest->goAway();
        }
        state_ = flies ? Flies : Leaves;
        if (flies) since_ = world.time();
        world.after(kLies, {ends, this, 0});
        tell(data().started, started_);
    }
    static void ends(world::World&, Object* self, int) { static_cast<PortableHole*>(self)->goAway(); }
    void tell(world::MessageList& common, world::MessageList& own) {
        const world::Delivery delivery{pack()->root().place(), pack()->root().speed()};
        for (world::MessageList* list : {&common, &own}) world.send(*list, this, &pack()->rootPack()->root(), &delivery);
    }
    void leaveList() {
        auto& all = world.notes.get<Holes>().all;
        if (const auto it = std::find_if(all.begin(), all.end(), [&](const auto& hole) { return hole.get() == this; }); it != all.end()) all.erase(it);
    }
    void goAway();
    void finish();
    void fly();
    void drawIn();
    void squeeze(const world::Pack& whom, float part);

    float since_ = 0;                                                             // +44; while a car is drawn in: when it is there
    State state_ = Held;                                                          // +48
    physics::Pose place_;                                                         // +4c: where it lies
    world::Ref<world::Pack> by_;                                                  // +68
    world::Ref<world::Object> weapon_;                                            // +6c
    world::Ref<world::Pack> victim_;                                              // +70
    world::MessageList started_, stopped_, bounced_, landed_, drawnIn_, swallowed_;  // +14 to +40
};

// 0xabb90: nothing up to the top can move
bool stands(const physics::Frame& frame) {
    for (const physics::Frame* f = &frame; f; f = f->parent)
        if (physics::jointOf(*f).kind() != physics::JointKind::Rigid) return false;
    return true;
}

// PS2 0x26d4f0 calls 0x23e790 with a downward ray from one unit above the
// hole. The mesh query backs up two more and tests the current frame poses.
void floorBelow(const world::Pack& pack, const V3& centre, V3& at, V3& up) {
    const auto* mesh = pack.shared->data.mesh;
    if (!mesh) return;
    const V3 from = centre + V3{0, 0, 3};
    std::vector<V3> points;
    points.reserve(mesh->vertices.size());
    for (const auto& v : mesh->vertices) {
        if (v.frame >= pack.frames.size()) return;
        points.push_back(point(pack.frames[v.frame]->place(), v.position) - from);
    }
    f32 best = 6;
    for (const auto& triangle : mesh->triangles) {
        const auto& i = triangle.corner;
        const V3 &a = points[i[0]], &b = points[i[1]], &c = points[i[2]];
        const auto normal = cross(b - a, c - a);
        const f32 height = -dot(normal, a);
        if (normal.z <= 0.0009765625 || height <= 0.0009765625 || height >= best * normal.z) continue;
        if (cross(a, b - a).z < 0 || cross(c - a, a).z < 0 || cross(b, c - b).z < 0) continue;
        best = height / normal.z;
        up = normal;
    }
    if (best < 6) {
        normalize(up);
        at = {from.x, from.y, from.z - best};
    }
}

physics::Answer PortableHole::contact(const physics::Contact& contact) {
    using physics::Answer;
    if (contact.otherShape->byte(0x0f) & 0x10) return Answer::Ignore;
    if (victim_) return Answer::Stop;
    const bool near = contact.shape->byte(0x0e) == 4;  // the wide one, for cars
    world::Pack& whom = *contact.other->owner->pack;
    if (state_ == Flies && !near && stands(*contact.other)) {
        const V3 &v = contact.frame->speed.linear, &w = contact.frame->speed.angular;
        const bool later = world.setup.rules.overdrive();
        if (later && contact.edge) return Answer::Go;
        const double limit = later ? 4096.0 : 1024.0;  // PS2 0x26d4f0
        if (!(w.z * w.z + w.y * w.y + v.z * v.z + w.x * w.x + v.y * v.y + v.x * v.x <= limit)) return Answer::Go;
        V3 up = contact.normal, at = contact.otherPoint;
        // What it lies on is what one sees there
        if (later) floorBelow(whom, contact.frame->pose.position, at, up);
        else if (const auto seen = meetAt(world, *contact.other->owner, contact.frame->pose.position, -kUpwards)) {
            up = rotate(seen->frame->place().turn, axisX(seen->at.turn));
            at = point(seen->frame->place(), seen->at.position);
        }
        place_.position = at;
        if (!(up.z >= 0.75)) return Answer::Go;
        const f32 x = up.x * 0.125, y = up.y * 0.125;
        place_.position = {static_cast<double>(x) + at.x, static_cast<double>(y) + at.y, up.z * 0.125 + at.z};
        since_ = world.time();
        state_ = Lands;
        world.space->ignore(*pack()->body, *whom.body, 60);
        const V3 own = axisZ(frame->place().turn);
        if (own.z * up.z + own.y * up.y + up.x * own.x < 0) up = -up;
        place_.turn = physics::bringZ(up);
        tell(data().landed, landed_);
        return Answer::Stop;
    }
    if (state_ == Lies && near && whom.shared->toyed) {
        world.forget(this, ends);
        whom.notes.get<world::DriverCues>().bits |= world::DriverCues::kHelpless | world::DriverCues::kThreatened;
        // 0xabcf0
        victim_ = &whom;
        state_ = DrawsIn;
        since_ = static_cast<float>(static_cast<double>(world.time()) + data().pullTime);
        if (world::Camera* camera = world.cameraOf(&whom)) camera->standStill(2);
        physics::SoftBodies& soft = world.space->softBodies();
        soft.change(*whom.root().body, {0, SoftForm::Block});
        soft.bendAsOne(*whom.root().body);
        whom.standAside(true);
        using physics::CarControl;
        if (Car* car = carOf(whom)) car->takeOver(1e6, 2, CarControl::kStiff | CarControl::kDisableDriving | CarControl::kDisableStickiness | CarControl::kDisableFlightStabilizer);
        pack()->rootPack()->standAside(true);
        return Answer::Stop;
    }
    return near ? Answer::Ignore : Answer::Go;
}

void PortableHole::finish() {  // 0xabed0
    if (victim_->active) {
        world.space->restore(*victim_->root().body);
        if (world.setup.rules.overdrive()) {  // PS2 0x26c360, HD 0x46f28
            auto& root = *victim_->root().body;
            victim_->hidden = false;
            world.space->softBodies().bendAsData(root);
            victim_->standAside(false);
            if (Car* car = carOf(*victim_)) car->takeOver(0, 2, 0);
            // A wreck disappears down the hole. Only a survivor is thrown back out.
            const auto swallow = [&] {
                wreckEvent(*victim_, by_.get());
                return true;
            };
            if (wound(*victim_, {1, 10, by_.get(), weapon_.get()}, swallow)) {
                const V3 up{aside(world.random) * 4.0, aside(world.random) * 4.0, 20};
                physics::pushToSpeed(root, {up, cross(up, world.up())}, 7);
            }
        } else victim_->setDamage(5, by_.get(), weapon_.get(), 10);
    }
    victim_ = {};
}

void PortableHole::goAway() {  // 0xac2d0
    if (victim_) return;
    leaveList();
    if (packInactive || state_ == Shrinks) return;
    state_ = Shrinks;
    pack()->standAside(true);
    SoftBody& body = world.space->softBodies().force(*pack()->root().body);
    const bool later = world.setup.rules.overdrive();  // PS2 0x26bf40
    if (later) swell(body, 2, 8, 0.75);
    else swing(body, 0.25f, 1, 8);
    const float least = later ? 0 : 0.01f;
    pullToSize(world, body, {least, least, least}, later ? 1.5f : 1, 10, 8, {[](world::World&, Object* self, int) {
                                                                  if (auto* pack = static_cast<world::Pack*>(self); pack->active) pack->deactivate();
                                                              },
                                                              pack(), 0});
}

// It starts from the car's hand with what the car moves there, but not upwards
void PortableHole::fly() {
    state_ = Flies;
    since_ = world.time();
    if (!by_ || !by_->active) return;
    physics::Frame& own = *frame->body;
    physics::Pose place = uprightPlace(*by_);
    place.position = own.pose.position;
    const physics::Frame& car = *by_->root().body;
    V3 speed = physics::speedAt(car, place.position);
    const V3 ahead = axisX(place.turn), up = axisZ(place.turn);
    const V3& v = car.speed.linear;
    const double rises = (v.x - speed.x) * up.x + (v.z - speed.z) * up.z + (v.y - speed.y) * up.y;
    const f32 y = up.y * rises, z = up.z * rises;
    speed = {up.x * rises + speed.x, static_cast<double>(y) + speed.y, static_cast<double>(z) + speed.z};
    const f32 aheadY = ahead.y * kAhead, aheadZ = ahead.z * kAhead, fast = static_cast<double>(aheadZ) + speed.z;
    const physics::Motion to{{ahead.x * kAhead + speed.x, static_cast<double>(aheadY) + speed.y, fast + static_cast<double>(kRises)}, up};
    physics::putAt(own, place);
    physics::pushToSpeed(own, to, 4);
}

void PortableHole::step() {  // 0xac570
    physics::Frame& own = *frame->body;
    switch (state_) {
        case Held:
        case Lies:
        case Shrinks: return;
        case Leaves: return fly();
        case Flies: {  // it flaps
            SoftBody* body = world.space->softBodies().bend(own);
            if (!body) return;
            const f32 beat = static_cast<double>(world.ticks() >> 4 & 1) - 0.5;
            if (const auto bent = body->bent({V3{0, 0, beat}, V3{0, 0, -beat}, V3{0, 0, beat}}, true)) push(*body, *bent);
            return;
        }
        case Lands: {
            const V3 way = place_.position - own.pose.position, turn = axisAngle(turnOver(own.pose.turn, place_.turn));
            if (way.x * way.x + turn.z * turn.z + turn.y * turn.y + turn.x * turn.x + way.z * way.z + way.y * way.y > 0.00390625) {
                physics::pushInWorld(own, {physics::springPull(way, own.speed.linear, 12, 1), physics::springPull(turn, own.speed.angular, 12, 1)}, 7);
                return;
            }
            state_ = Lies;
            world.space->swapJoint(own, physics::JointKind::Rigid);
            own.soft = {};
            return;
        }
        case DrawsIn:
        case Swallows: break;
    }
    if (!victim_->active) {
        victim_ = {};
        return goAway();
    }
    if (state_ == DrawsIn) return drawIn();

    // 0xac400
    const f32 part = (static_cast<double>(world.time()) - since_) / data().pullTime;
    physics::Pose place = victim_->root().place();
    turnAbout(place.turn, 2, static_cast<double>(world.stepLength()) * kWhirl);
    victim_->setPlace(place);
    if (world.setup.rules.overdrive()) {  // PS2 0x26c560, 0x26ce60
        auto& root = *victim_->root().body;
        const double phase = part * 3.0;
        if (phase > 1) victim_->hidden = true;
        const double height = phase > 1 ? 1 : 3 * (1 - phase * 1.5);
        const V3 way = own.pose.position + kUpwards * height - place.position;
        const V3 turn = axisAngle(turnOver(place.turn, physics::bringZ(kUpwards)));
        if (part < 1) {
            physics::pushInWorld(root, {physics::springPull(way, root.speed.linear, 6, 0.5), physics::springPull(turn, root.speed.angular, 6, 1)}, 2);
            auto& body = world.space->softBodies().force(root);
            SoftPoints to = body.points();
            const V3 centre = pointBack(place, own.pose.position);
            for (V3& p : to.at) p += (centre - p) * 1.125;
            body.pullTo(to, 16, 0);
        }
    } else squeeze(*victim_, part.value());
    if (!(part >= 1)) return;
    finish();
    tell(data().swallowed, swallowed_);
    goAway();
}

// First it hangs above the hole
void PortableHole::drawIn() {
    physics::Frame& whom = *victim_->root().body;
    const V3 &here = frame->body->pose.position, &there = whom.pose.position;
    const V3 turn = axisAngle(turnOver(whom.pose.turn, physics::bringZ(kUpwards)));
    const f32 x = kUpwards.x * kAbove + here.x, y = kUpwards.y * kAbove + here.y;
    const V3 way{static_cast<double>(x) - there.x, static_cast<double>(y) - there.y, static_cast<double>(f32(kUpwards.z * kAbove)) + here.z - there.z};
    const bool later = world.setup.rules.overdrive();
    const double rate = later ? 6 : 8;
    physics::pushInWorld(whom, {physics::springPull(way, whom.speed.linear, rate, 0.5), physics::springPull(turn, whom.speed.angular, rate, later ? 1 : 0.5)}, later ? 2 : 7);
    if (!(world.time() > since_)) return;
    since_ = world.time();
    state_ = Swallows;
    victim_->standAside(true);
    if (!world.setup.rules.overdrive()) world.space->swapJoint(*victim_->root().body, physics::JointKind::Rigid);
    tell(data().drawnIn, drawnIn_);
}

// Then every place of it goes to the hole's, the nearest first
void PortableHole::squeeze(const world::Pack& whom, float part) {  // 0xabf10
    if (part <= 0) return;
    SoftBody* body = world.space->softBodies().bend(*whom.root().body);
    if (!body) return;
    spring(*body, {5000, 1});
    const physics::Pose& place = whom.root().place();
    const SoftPoints rest = body->rest({0, SoftForm::Block});
    const V3 to = worldPoint();
    std::vector<V3> ways;
    std::vector<f32> lengths;
    f32 most = -1;
    for (const V3& p : rest.at) {
        const V3 way = to - point(place, p);
        const double length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
        ways.push_back(way), lengths.push_back(length);
        if (length > most) most = length;
    }
    SoftPoints by{{0, SoftForm::Block}, {}};
    const f32 per = 1.0 / most, gone = static_cast<double>(part) + part;
    for (size_t i = 0; i < ways.size(); i++) {
        const double much = 1.0 - per * lengths[i] + gone;
        const f32 times = much < 1 ? std::max(f32(much).value(), 0.0f) : 1.0f;
        by.at.push_back(rotateBack(place.turn, ways[i]) * times);
    }
    push(*body, by);
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_portableHole, rerun::funcs::HoleShared, rerun::funcs::PortableHole);
}
