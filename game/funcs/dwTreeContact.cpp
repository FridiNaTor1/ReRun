// Trees and the posts of gates bend away from what drives into them (0x54b30); who leans on a tree without speed is pushed back towards the
// nearest path. The disc has it on cfTR3treestraightA1 and C1 and on cfGenericCheckpointGate, which is no tree.
#include <algorithm>

#include "funcs/dance.h"
#include "funcs/lean.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/way.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    bool isTree = false;  // +34
    void load(Fields& f) override { f("isTree", isTree); }
};

constexpr physics::SoftForm kCurved{0, physics::SoftForm::Curved};

struct TreeContact final : Func {
    using Func::Func;
    bool tree() const { return static_cast<const Shared&>(*shared).isTree; }

    // PS2 0x2a6910, 0x2a5f90. The gates and arrows join when switched on.
    // A tree with no team joins on its first hard hit.
    void runs(bool on) override {
        if (!world.setup.rules.overdrive()) return;
        if (!on) {
            world.endEachStep(this);
            dancing = false;
        } else if (pack()->team) startDancing();
    }

    void state(StateHash& h) const override {
        Func::state(h);
        if (world.setup.rules.overdrive()) h.add(dancing);
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (world.setup.rules.overdrive()) {  // PS2 0x2a5f90, HD 0xa15c0. Who leans on it is not pushed back
            if (c.speed < 12.0) return physics::Answer::Go;
            if (!pack()->team) startDancing();
            hitLater(world.space->softBodies().force(*frame->body), c);
            return physics::Answer::Go;
        }
        if (c.speed >= 12.0) {
            if (physics::SoftBody* body = world.space->softBodies().bend(*frame->body)) hit(*body, c);
            return physics::Answer::Go;
        }
        if (c.depth < 1.0 || !tree()) return physics::Answer::Go;
        Pack& car = *c.other->pack->owner->rootPack();
        if (!car.driven) return physics::Answer::Go;
        physics::Frame& root = *car.root().body;
        const V3& v = root.speed.linear;
        if (v.x * v.x + v.y * v.y + v.z * v.z > 256.0) return physics::Answer::Go;
        back(car, root);
        return physics::Answer::Stop;  // 3 there
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Force) {
            Pack& all = *frame->pack->rootPack();
            world.space->wake(*all.body);
            physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
            if (!body) return;
            const V3& force = static_cast<const Force&>(message).force;
            blow(*body, {force.x, force.y, 0});
        }
        Func::receive(message, delivery);
    }

private:
    bool dancing = false;
    void startDancing() {
        if (dancing) return;
        dancing = true;
        world.eachStep({[](World&, Object* self, int) {  // 0x2a5ec0
            auto& root = static_cast<TreeContact&>(*self).pack()->root();
            if (root.shared->data.byte(0x2f) != physics::SoftForm::Curved && !root.body->children.empty())
                funcs::dance(*root.body->children.front()->owner);
            else funcs::dance(root);
        }, this, 0});
    }

    void swing(physics::SoftBody& body, double damping) {
        if (body.priority > 7) return;
        body.priority = 7;
        body.setSpring(4, damping);
    }

    // Posts and trees alike: above its middle the upper end gives way, below it the middle. One step of a spring, its own stays as it is
    void hitLater(physics::SoftBody& body, const physics::Contact& c) {
        const physics::Pose& at = frame->place();
        const V3 way = rotateBack(at.turn, c.normal);
        const double half = body.shape->half.x * 0.5;  // l1_frame +9c, and +90 is the middle
        const bool above = pointBack(at, c.point).x >= body.shape->centre.x;
        const double by = half * (above ? 1.5 : 1.25);
        const V3 aside(0, way.y * by, way.z * by);
        body.bendTo({V3(), V3(-half * 0.5, 0, 0) + (above ? V3() : aside), V3(-half, 0, 0) + (above ? aside : V3())}, 12, 0);
    }

    void hit(physics::SoftBody& body, const physics::Contact& c) {
        const physics::Pose& at = frame->place();
        const V3 way = rotateBack(at.turn, {c.normal.x, c.normal.y, 0});
        const double rate = static_cast<double>(physics::kStepRate);
        if (tree()) {
            const bool swings = world.random.next() & 1;  // the top goes far with it, or stays behind
            const double by = rate * (swings ? 0.25 : 0.125), top = swings ? 3.0 : -1.0;
            const f32 x = way.x * by, y = way.y * by;
            const double z = by * way.z;
            body.bendTo({V3(), V3(x, y, z), V3(x * top, y * top, z * top)}, 8, 0);
            swing(body, 0);
            return;
        }
        physics::SoftPoints to = body.rest(kCurved);
        const V3 far(f32(way.x * 0.125 * rate), f32(way.y * 0.125 * rate), f32(way.z * 0.125) * rate);
        to.at[3] = {far.x * 0.5 + to.at[3].x, far.y * 0.5 + to.at[3].y, f32(far.z * 0.5) + to.at[3].z};
        // Where it was hit, from one post to the other
        const f32 across = std::clamp(static_cast<double>(f32(pointBack(at, c.middle).y * 0.0625)), -0.5, 0.5);
        to.at[4] = between(to.at[4], f32(std::fabs(across - 0.5)), far + to.at[4]);
        to.at[5] = between(to.at[5], f32(std::fabs(across + 0.5)), far + to.at[5]);
        to.at[6] = between(to.at[6], f32(std::fabs(across)), far + to.at[6]);
        body.pullTo(to, 12, 0);
        swing(body, 0.375);
    }

    // Towards the path and along it
    void back(Pack& car, physics::Frame& root) {
        V3 place, way;
        wayOf(car).at(place, way);
        const physics::Pose& at = root.pose;
        const V3 off(place.x - at.position.x, place.y - at.position.y, (place.z - at.position.z) + 2.0);
        physics::Motion push;
        push.linear = physics::springPull(off, root.speed.linear, 0.5, 1);
        const V3 front = axisX(at.turn);
        const bool forward = front.z * way.z + front.y * way.y + way.x * front.x > 0.0;
        const V3 turn = axisAngle(turnOver(at.turn, physics::along(forward ? way : -way)));
        push.angular = physics::springPull(turn, root.speed.angular, 1, 1);
        physics::pushInWorld(root, push, 7);
    }

    void blow(physics::SoftBody& body, V3 way) {
        const physics::Pose& at = frame->place();
        const physics::FrameData& data = *frame->body->body;
        if (tree()) {
            const f32 wide = std::max<double>(body.shape->half.x, body.shape->half.z) * 2.0;
            const f32 force = std::sqrt(way.y * way.y + way.x * way.x);
            normalize(way);
            const V3 own = rotateBack(at.turn, way);
            const double most = f32(wide * 0.5);
            const double far = std::min(force * data.inverseMass * static_cast<double>(physics::kStepSeconds), most);
            funcs::leanOver(body, at, own, far, wide, 16);
            swing(body, 0);
            return;
        }
        physics::SoftPoints to = body.rest(kCurved);
        normalize(way);
        const double by = static_cast<double>(physics::kStepRate) * 0.0625;
        V3 &foot = to.at[3], &a = to.at[4], &b = to.at[5], &c = to.at[6];
        foot = {way.x * by + foot.x, f32(way.y * by) + foot.y, f32(way.z * by) + foot.z};
        const V3 ab(a.x * 0.25 + b.x * 0.25, 0, f32(a.z * 0.25) + f32(b.z * 0.25));
        const double z = ab.z + f32(c.z * 0.5);
        const V3 middle(ab.x + c.x * 0.5, (f32(a.y * 0.25) + b.y * 0.25) + c.y * 0.5, z);
        const physics::Q4 turn = physics::along({middle.x - foot.x, middle.y - foot.y, z - foot.z});
        for (V3* p : {&a, &b, &c}) *p = rotate(turn, *p - middle) + middle;
        body.pullTo(to, 8, 0);
        swing(body, 0.375);
    }
};

}  // namespace

RERUN_FUNC(dwTreeContact, Shared, TreeContact);

}  // namespace rerun::world
