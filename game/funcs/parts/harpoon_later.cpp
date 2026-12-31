// dp_harpoon as a javelin of the later versions. All addresses in here are the HD version's (PS3, Europe). Their harpoon gun and ballista shoot the same
// thing with other amounts (`strength`)
#include <algorithm>
#include <cmath>
#include <utility>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/harpoon.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "physics/stunt.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::Answer;
using physics::f32;
using physics::V3;

struct Strength {
    double amount;
    int points;
};
// 0x3b578 to 0x3b580, 0x3b6f4 to 0x3b750
constexpr Strength kJavelin{0.8, 7}, kArrow{1.0, 8}, kHarpoon{1.12, 10};

void loseHold(const world::Pack& pack) {  // 0x3b4e0
    if (Car* car = carOf(pack)) car->takeOver(0.25, 2, 0x0f);
}

bool there(const world::Pack& pack) { return pack.active && pack.shallBeActive; }

void push(physics::Frame& root, const V3& linear, const V3& angular) {
    const physics::FrameData& whole = physics::wholeBody(root);
    root.pack->space->push(root, {linear * static_cast<double>(whole.bundledMass), angular * static_cast<double>(whole.bundledInertia)});
}

}  // namespace

Answer Harpoon::laterContact(const physics::Contact& contact) {
    const world::Delivery there = deliveryOf(contact);
    if (stuck_) return physics::isFixed(*contact.other) ? Answer::Ignore : Answer::Go;
    if (contact.otherShape->byte(0x0f) & 0x11) return Answer::Go;
    const world::Ref<world::Pack> top = there.from->pack->rootPack();
    if (std::none_of(struck_.begin(), struck_.end(), [&](const auto& one) { return one == top; })) {
        struck_.push_back(top);
        const Strength& s = thrown ? kJavelin : ballista() ? kArrow : kHarpoon;
        if (top->active && top->damage != 5 && !slash(*top, {s.amount, s.points, by.get(), weapon.get()}, contact.middle, -contact.normal)) return Answer::Stop;  // that was its end: on
    }
    const physics::Frame& root = *top->root().body;
    const physics::JointKind joint = physics::jointOf(root).kind();
    const bool moves = joint == physics::JointKind::Free || joint == physics::JointKind::FreePoint;
    if (!moves || shielded(*top)) {
        if (joint != physics::JointKind::Rigid || contact.edge) return Answer::Go;  // where edges alone graze it flies on
        laterStick(*top, contact, there);
        return Answer::Stop;
    }
    if (!on_.empty()) return Answer::Go;

    // It stays in it, and what it hits flies on with it
    on_.push_back(top);
    if (top->driven) {
        loseHold(*top);
        uint32_t& cues = top->notes.get<world::DriverCues>().bits;
        cues |= world::DriverCues::kHelpless | world::DriverCues::kThreatened;
        cues = (cues & ~0x100u) | 0x200;  // of kFellBack
        world.shakePad(top.get(), 0.9f, 0.9f, 0.25f, 10);
    }
    physics::Frame &own = *pack()->root().body, &body = *top->root().body;
    const double rate = world.space->softBodies().time.rate;
    push(body, (own.speed.linear - body.speed.linear) * rate, body.speed.angular * -rate);
    if (world::Camera* camera = world.cameraOf(top.get())) camera->standStill(2);
    hangs_ = turnFromTo(body.pose.turn, own.pose.turn);  // at once in the original
    world.bursts.star(*top);  // 0x1b0608
    hear(data().attach, contact.middle);
    return Answer::Stop;
}

void Harpoon::laterStick(world::Pack& in, const physics::Contact& contact, const world::Delivery& there) {
    const V3 way = axisX(frame->place().turn);
    stuck_ = true;
    in_ = there.from;
    const bool player = !on_.empty() && on_.front()->active && on_.front()->player;
    until_ = static_cast<float>(static_cast<double>(world.time()) + (player ? 1.0 : 1.75) * 1.5);
    V3 normal = -contact.normal;
    if (normal.z > 0) normal.z = 0, physics::normalize(normal);  // it never points up
    // Not steeper in it than 30 degrees from where it came
    if (const f32 same = dot(way, normal); same < -0.75) {
        normal = way;
    } else if (same < 0.5) {
        normal = normal + way * (std::sqrt(1.0 - same * same) * static_cast<double>(0.5773f) - same);
        physics::normalize(normal);
    }
    const physics::Pose& hit = in_->place();
    normal_ = rotateBack(hit.turn, normal);
    point_ = pointBack(hit, contact.middle) + normal_ * (boxAtRest(*pack()).half.x * 0.25);
    world.raise({4, pack(), &in.root(), there, 0});
    hear(data().stuck, there.place.position);
    V3 swing = cross(way, normal);
    physics::normalize(swing);
    world.space->wake(*pack()->rootPack()->body);
    if (on_.empty()) frame->body->joint->setSpeed({frame->speed().linear, swing * 8.0});
    else world.shakePad(on_.front().get(), 0.7f, 0.7f, 0.25f, 8);
}

void Harpoon::laterStep() {
    if (const std::optional<physics::Q4> turn = std::exchange(hangs_, std::nullopt); turn && !on_.empty() && there(*on_.front())) pack()->attach(on_.front()->root(), {{}, *turn});
    physics::Frame& root = *pack()->root().body;
    if (world.time() > until_ || (stuck_ && !(in_->body && in_->body->active)) || (!stuck_ && !on_.empty() && dot(root.speed.linear, root.speed.linear) < 256)) return laterEnd();
    if (!on_.empty() && !on_.front()->active) on_.clear();
    if (!on_.empty()) {
        // Thin about its shaft, or drawn back by what pushes it
        world::Pack& whom = *on_.front();
        loseHold(whom);
        if (world::Camera* camera = world.cameraOf(&whom)) camera->standStill(2);
        if (physics::SoftBody* body = world.space->softBodies().bend(*whom.root().body)) {
            const V3 shaft = rotateBack(whom.root().place().turn, axisX(root.pose.turn));
            const double half = world.space->softBodies().shape(*whom.root().body)->half.x;
            V3 end = shaft * -half;
            if (stuck_) {
                V3 pushed = (world.gravity() - whom.root().body->joint->acceleration().linear) * 0.015625;
                limitLength(pushed, 0.75);
                end = rotateBack(whom.root().place().turn, pushed) * half;
            }
            if (!body->bendTo({end, V3{}, end}, 8, 0.5)) {
                physics::SoftPoints points = body->rest(body->form());
                for (V3& p : points.at) p = p - shaft * (dot(shaft, p) * 0.75);
                body->pullTo(points, 8, 0.5);
            }
        }
    }
    if (!stuck_) return;
    const V3 speed = root.speed.linear, turns = root.speed.angular;
    const double step = world.stepLength(), rate = world.space->softBodies().time.rate;
    const V3 turning = axisAngle(turnOver(root.pose.turn, physics::along(rotate(in_->place().turn, normal_))));
    const V3 angular = physics::springPull(turning, turns, 4, 0);
    // Where it will be turned to, and where its hole will be then
    physics::Q4 next = root.pose.turn;
    turnBy(next, (angular * step + turns) * step);
    V3 hole = softPoint(*in_->body, point_);
    hole = hole + speedAt(*in_->body, hole) * step;
    const V3 middle = hole - axisX(next) * boxAtRest(*pack()).half.x;
    push(root, ((middle - root.pose.position) * rate - speed) * rate, angular);
}

void Harpoon::laterEnd() {
    const world::Ref<world::Pack> whom = on_.empty() ? nullptr : on_.front();
    on_.clear();
    if (whom && whom->active)
        if (Car* car = carOf(*whom)) physics::throwOver(car->car, {}, 0.875, 0, false, {0, 0, 1}, world.gravity().z);
    if (pack()->active && pack()->damage != 5) pack()->burst();
}

}  // namespace rerun::funcs
