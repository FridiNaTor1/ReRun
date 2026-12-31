// The seeking missile: turns towards its target, or on ahead without one, faster the farther it has to go, and explodes near it or at what it hits
#include "funcs/seeking_missile.h"

#include <algorithm>
#include <cmath>

#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/pull.h"
#include "funcs/weapon.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

struct SeekingMissile::Shared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float thrust = 0, turning = 0;                 // +34, +38: accelerations
    float byWay = 0, least = 0, most = 0;          // +3c, +40, +44: thrust times this for each metre to go, within these
    float near = 0;                                // +48
    V3 above;                                      // +4c: aims beside its target
    float bending = 0;                             // +58
    float glancing = 0;                            // +5c: what is fixed must be hit at less than this from straight on
    world::Ref<world::Object> launch, track;       // +60, +68 (never read)
    world::MessageList fired;                      // +70
    std::string mark;                              // +78
    void load(world::Fields& f) override {
        f("m1_forwardSpeed", thrust), f("m1_turnSpeed", turning), f("m1_linDistanceFactor", byWay), f("m1_minDistanceFactor", least);
        f("m1_maxDistanceFactor", most), f("m1_explodeDistance", near), f("m1_targetOffset", above), f("m1_bendFactor", bending);
        if (world.setup.rules.overdrive()) most = 1;
        f("m1_glancingCollisionAngle", glancing), f("m1_launchSound", launch), f("m1_trackSound", track), f("m1_fireMessages", fired);
        f("m1_targetHelperPid", mark);
    }
};

const SeekingMissile::Shared& SeekingMissile::data() const { return static_cast<const Shared&>(*shared); }

void SeekingMissile::packActive(bool active) {
    if (!active) ready_ = false, loseTarget();  // 0xec6c0
}

void SeekingMissile::begin() {
    if (packInactive) return;
    ready_ = true;
    flies_ = broken_ = false;
    target_ = nullptr, mark_ = nullptr;
    // Flat along its way at first, and springs open
    if (physics::SoftBody* body = world.space->softBodies().bend(*pack()->root().body)) {
        body->scale({0, 1, 1});
        spring(*body, {25, 1});
    }
    pack()->hidden = false;
}

void SeekingMissile::receive(const world::Message& message, const world::Delivery& delivery) {  // 0xec470
    if (message.kind == world::MessageKind::Spawned) {
        exploder_ = dynamic_cast<Exploder*>(pack()->find("jh_Exploder", false));
        if (exploder_) {
            exploder_->by = delivery.from ? delivery.from->pack->rootPack() : nullptr;
            exploder_->weapon = dynamic_cast<world::Func*>(delivery.sender);
        }
        world.after(world.stepLength(), {[](world::World&, Object* self, int) { static_cast<SeekingMissile*>(self)->begin(); }, this, 0});
    } else if (message.kind == world::MessageKind::Damage) {
        if (!ready_) return;
        const int state = static_cast<const world::Damage&>(message).newState;
        if (broken_) {
            if (state == 0 && !packInactive) broken_ = false;  // 0xebb20
        } else if (state >= 2 && state <= 4) {
            loseTarget();
            broken_ = state != 2;
        }
    }
    Func::receive(message, delivery);
}

physics::Answer SeekingMissile::contact(const physics::Contact& c) {
    if (!ready_ || !flies_ || broken_ || world.time() < touchesFrom_) return physics::Answer::Go;
    const world::Delivery from = deliveryOf(c);
    world::Pack& other = *from.from->pack;
    const physics::Frame* top = from.from->body;
    while (top->parent) top = top->parent;
    if (other.kind() == 1 && top->joint->ways() == 0) {
        V3 way = worldSpeed().linear;
        normalize(way);
        if (way.z * -c.normal.z + way.y * -c.normal.y + way.x * -c.normal.x <= physics::cosine(data().glancing)) return physics::Answer::Go;
    }
    if (exploder_ && other.rootPack() != exploder_->by.get()) exploder_->explode(other.kind() == 6 ? &other : nullptr);
    return physics::Answer::Go;
}

void SeekingMissile::fire() {
    touchesFrom_ = world.time() + 0.25f;
    flies_ = true;
    if (const auto* sound = dynamic_cast<const world::Resource*>(data().launch.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
    world.send(static_cast<Shared&>(*shared).fired, this, &pack()->rootPack()->root(), nullptr);
}

void SeekingMissile::aimAt(world::Pack* target) {
    target_ = target;
    if (data().mark.empty()) return;
    if (mark_) mark_->detachLater(true);
    if (!target) return;
    const world::Ref<world::Pack> made = throwBatch(world, data().mark, target->root().place(), target->root().speed());
    mark_ = made.get();
    if (made) made->attachLater(target->root(), {});
}

void SeekingMissile::loseTarget() {
    if (mark_ && mark_->active) {
        mark_->detachLater(true);
        mark_->setDamage(5);
        mark_ = nullptr;
    }
    target_ = nullptr;
}

void SeekingMissile::step() {  // 0xebf60
    if (!ready_ || !flies_ || broken_ || pack()->rootPack() != pack()) return;
    const Shared& s = data();
    const physics::Q4 turn = worldPlace().turn;
    const V3 ahead = axisX(turn);
    // PS2 0x2d7d60 and 0x1f2430. The fuse checks the centre, the missile aims above the root.
    if (world.setup.rules.overdrive()) {
        V3 turnBy{};
        double scale = 1;
        if (world::Pack* at = target_.get()) {
            if (!at->active) {
                aimAt(nullptr);
                return;
            }
            const V3 from = worldPoint(), offset = at->middle() - from;
            const double squared = dot(offset, offset);
            if (squared < s.near * s.near) {
                if (exploder_) exploder_->explode();
                return;
            }
            scale = std::clamp(squared * s.byWay * s.byWay, double(s.least), double(s.most));
            const V3 towards = at->root().place().position + V3{0, 0, 3.5} - from;
            turnBy = cross(ahead, towards);
            const double size = std::sqrt(dot(turnBy, turnBy)), same = dot(ahead, towards);
            if (size > 0) turnBy = turnBy * (physics::arcTangent(size, same) / size);
            else if (same < 0) turnBy = {0, 0, 3.1415927f};
        }
        const physics::FrameData& body = physics::wholeBody(*frame->body);
        world.space->push(*frame->body, {ahead * (s.thrust * scale * body.bundledMass), turnBy * (s.turning * body.bundledInertia)});
        bend();
        return;
    }
    V3 thrust, towards;
    if (world::Pack* at = target_.get(); at && at->active) {
        const V3 from = worldPoint(), there = at->root().place().position;
        const double y = static_cast<double>(there.y) - from.y;
        const f32 x = static_cast<double>(there.x) - from.x, z = static_cast<double>(there.z) - from.z;
        const double length = std::sqrt(y * y + z * z + x * x);
        const f32 far = length;
        if (length < s.near) {
            if (!exploder_) return;
            if (const auto* shrunk = pack()->notes.find<IsShrunk>(); shrunk && shrunk->on) exploder_->thaw();
            if (exploder_) exploder_->explode(at);
            return;
        }
        V3 aim = there + s.above;
        const V3 own = worldSpeed().linear;
        const double fast = std::sqrt(own.x * own.x + own.y * own.y + own.z * own.z);
        if (fast > 1) {  // where the target will be
            const V3 speed = at->root().speed().linear;
            const f32 part = 1.0 / f32(fast), aside = far * speed.x * part, up = far * speed.z;
            aim = {aside + aim.x, far * speed.y * part + aim.y, up * part + aim.z};
        }
        towards = aim - from;
        normalize(towards);
        const f32 times = std::max<double>(std::min<double>(f32(far * s.byWay), s.most), s.least);
        thrust = {static_cast<double>(s.thrust) * ahead.x * times, f32(ahead.y * s.thrust) * times, f32(ahead.z * s.thrust) * times};
    } else {
        towards = ahead;
        thrust = ahead * static_cast<double>(s.thrust);
    }
    const V3 turning = axisAngle(turnOver(turn, physics::along(towards))) * static_cast<double>(s.turning);
    const physics::FrameData& body = physics::wholeBody(*frame->body);
    world.space->push(*frame->body, {thrust * static_cast<double>(body.bundledMass), turning * static_cast<double>(body.bundledInertia)});
    bend();
}

void SeekingMissile::bend() {
    physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
    if (!body) return;
    // Its tail stays behind when it is pushed to a side
    const V3 pushed = rotateBack(worldPlace().turn, frame->body->joint->acceleration().linear);
    spring(*body, {500, 0.1f});
    physics::SoftPoints push{{0, physics::SoftForm::Curved}, std::vector<V3>(7)};
    push.at[3].y = -(pushed.y * data().bending);
    push.at[3].z = -(pushed.z * data().bending);
    body->push(push, f32(body->spring.way / (world.space->softBodies().time.rate - body->spring.speed)));
}

void SeekingMissile::state(world::StateHash& h) const {
    Func::state(h);
    h.add(ready_), h.add(flies_), h.add(broken_), h.add(mark_), h.add(exploder_), h.add(touchesFrom_), h.add(target_);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_SeekingMissile, rerun::funcs::SeekingMissile::Shared, rerun::funcs::SeekingMissile);
}
