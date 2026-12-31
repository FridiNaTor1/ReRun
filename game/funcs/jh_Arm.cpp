// The arms with which a driver holds a weapon. The original turns their joints while it draws the pack; the integrator goes on from there, so it
// belongs to the step (Func::drawn)
#include "funcs/arm.h"

#include <cmath>
#include <stdexcept>

#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void Arm::Shared::load(world::Fields& f) { f("m1_rightArm", right); }

void Arm::receive(const world::Message& message, const world::Delivery& delivery) {
    if (message.kind == world::MessageKind::Spawned) world.after(0, {[](world::World&, Object* self, int) { static_cast<Arm*>(self)->begin(); }, this, 0});
    Func::receive(message, delivery);
}

void Arm::state(world::StateHash& h) const {
    Func::state(h);
    h.add(target), h.add(reaches), h.add(ready_);
    h.add(upper_), h.add(lower_);
}

void Arm::begin() {
    if (packInactive) return;
    ready_ = true;
    target = {};
    reaches = false;
    bones_ = {};
    physics::Frame* bone = frame->body;
    for (size_t i = 0; i < bones_.size() && bone; i++) {
        bones_[i] = bone->owner;
        bone = bone->children.empty() ? nullptr : bone->children.front();
    }
    if (!bones_[2]) throw std::runtime_error("an arm without a hand: " + pack()->shared->name());
}

namespace {
f32 far(const world::Frame& a, const world::Frame& b) {
    const V3 &p = b.place().position, &q = a.place().position;
    const f32 z = static_cast<double>(p.z) - q.z;
    const double x = static_cast<double>(p.x) - q.x, y = static_cast<double>(p.y) - q.y;
    return std::sqrt(x * x + y * y + z * z);
}
// The same, summed up in another order: it stands there three times, and the last one is not like the others
f32 farUpper(const world::Frame& a, const world::Frame& b) {
    const V3 way = b.place().position - a.place().position;
    const double y = static_cast<double>(b.place().position.y) - a.place().position.y;
    return std::sqrt(y * y + way.z * way.z + way.x * way.x);
}

void turnJoint(world::Frame& frame, const physics::Q4& from, const physics::Q4& to) {
    physics::MovingJoint& joint = physics::jointOf(*frame.body);
    if (joint.kind() != physics::JointKind::Led) throw std::runtime_error("an arm's joint that is not led");
    physics::JointMemory m{};
    joint.remember(m);
    const physics::Q4 turn = physics::turnFromTo(from, to);
    m[3] = turn.w, m[4] = turn.x, m[5] = turn.y, m[6] = turn.z;  // behind its place
    joint.recall(m);
}
}  // namespace

bool Arm::find() {
    const f32 point = bones_[3] ? far(*bones_[2], *bones_[3]) : f32();
    const f32 lower = far(*bones_[1], *bones_[2]), upper = farUpper(*bones_[0], *bones_[1]);
    V3 to = target.position;
    if (bones_[3]) {
        const V3 ahead = axisX(target.turn);
        to = {target.position.x - point * ahead.x, target.position.y - f32(ahead.y * point), target.position.z - f32(ahead.z * point)};
    }
    to = to - frame->place().position;
    // The plane in which it bends stands upright on the car
    physics::Q4 turn = pack()->root().place().turn;
    V3 way = to;
    normalize(way);
    turn = physics::bringXY(way, axisZ(turn));
    const bool near = upper + lower >= std::sqrt(to.y * to.y + to.z * to.z + to.x * to.x);
    const V3 there = rotateBack(turn, to);
    const double both = upper * lower;
    f32 cosine = (there.y * there.y + there.x * there.x - (lower * lower + upper * upper)) / (both + both);
    if (cosine >= 1.0) cosine = 1.0;
    else if (cosine <= -1.0) cosine = -1.0;
    f32 bend = physics::arcTangent(std::sqrt((cosine + 1.0) * (1.0 - cosine)), cosine);
    if (!static_cast<const Shared&>(*shared).right) bend = -bend;
    const double s = physics::sine(bend), along = cosine * lower + upper;
    upper_ = turn;
    turnAbout(upper_, 2, f32(physics::arcTangent((there.y * along - there.x * s * lower) / (there.y * s * lower + there.x * along), 1)));
    lower_ = upper_;
    turnAbout(lower_, 2, bend);
    return near;
}

void Arm::drawn() {
    if (!ready_ || !bones_[2]) return;
    reaches = find();
    turnJoint(*bones_[0], bones_[0]->body->parent->pose.turn, upper_);
    turnJoint(*bones_[1], upper_, lower_);
    turnJoint(*bones_[2], lower_, target.turn);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Arm, rerun::funcs::Arm::Shared, rerun::funcs::Arm);
}
