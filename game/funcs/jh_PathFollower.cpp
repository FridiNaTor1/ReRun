// A thing that goes along a path: pushed towards a place that runs ahead of it, or carried along.
#include "funcs/arena.h"
#include "funcs/match_parts.h"
#include "funcs/path_controller.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    bool carried = false;            // +34: stands on the path
    float step = 0;                  // +38: that part of the whole way at a time
    float start = 0, spread = 0;     // +3c, +40
    V3 number44;                     // +44: m1_pathGcOffset, never read
    float thrust = 0, torque = 0;    // +50, +54
    float near = 0;                  // +58: how near it must come before the place goes on
    V3 linear, angular;              // +5c, +68: what slows it down
    float upright = 0;               // +74
    bool flat = false;               // +78: nothing pushes it up or down
    MessageList leaves, lands;       // +7c, +84
    void load(Fields& f) override {
        f("m1_lockToPath", carried);
        f("m1_pathStep", step);
        f("m1_pathStart", start);
        f("m1_pathStartOffset", spread);
        f("m1_pathGcOffset", number44);
        f("m1_thrust", thrust);
        f("m1_torque", torque);
        f("m1_distanceTolerance", near);
        f("m1_linDamping", linear);
        f("m1_angDamping", angular);
        f("m1_stabilizeSpeed", upright);
        f("m1_2dOnly", flat);
        f("m1_leaveGroundMsgs", leaves);
        f("m1_touchGroundMsgs", lands);
    }
};

struct PathFollower final : Func, Herded {
    using Func::Func;
    bool stands() const override { return onGround; }
    V3 ground() const override { return {0, 0, 1}; }

    bool going = false;       // +14
    bool onGround = false;    // +15
    bool touches = false;     // +16: the ground, in this step
    Weak<PathController> way;  // +18
    physics::Pose target;     // +1c

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(going), h.add(onGround), h.add(touches);
        h.add(target.position), h.add(target.turn);
    }

    void packActive(bool active) override {  // 0xfc5a0
        if (active) world.after(0.5f, {[](World&, Object* self, int) { static_cast<PathFollower*>(self)->begin(); }, this, 0});
        else going = false;
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0xfc0f0
        if (going && c.other->pack->kind == 1) touches = true;
        return physics::Answer::Go;
    }

    void step() override {  // 0xfc310
        if (!going || !way || !way->count()) return;
        Shared& s = data();
        if (s.carried) {
            pack()->setPlace(way->next());
        } else {
            physics::Frame& root = *pack()->root().body;
            const physics::Pose at = worldPlace();
            V3 to = target.position - worldPoint();
            V3 turn = physics::axisAngle(physics::turnOver(at.turn, target.turn));
            if (s.flat) to.z = 0, turn.x = 0, turn.y = 0;
            const f32 far = std::sqrt(to.x * to.x + to.z * to.z + to.y * to.y);
            physics::normalize(to);
            physics::normalize(turn);
            const physics::FrameData& body = physics::wholeBody(root);
            const auto force = [](const V3& along, float strength, f32 mass) {
                // What is left in the register and what is stored
                return V3(along.x * strength * mass, f32(along.y * strength) * mass, f32(along.z * strength) * mass);
            };
            world.space->push(root, {force(to, s.thrust, body.bundledMass), force(turn, s.torque, body.bundledInertia)});
            funcs::dampen(*world.space, root, s.linear, s.angular);
            funcs::turnUp(*world.space, *frame->body, {0, 0, 1}, s.upright);
            if (far <= s.near) target = way->next();
        }
        if (onGround != touches) {
            onGround = touches;
            MessageList& messages = onGround ? s.lands : s.leaves;
            if (!messages.empty()) world.send(messages, this, frame.get());
        }
        touches = false;
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }

    void begin() {  // 0xfc1f0
        if (packInactive) return;
        going = true;
        onGround = touches = false;
        way = dynamic_cast<PathController*>(pack()->find("jh_PathController", false));
        if (!way || !way->count()) return;  // the original falls over a missing one
        const Shared& s = data();
        const double random = world.random.next() * static_cast<double>(6.10370189e-05f) - 1.0;
        way->seek(static_cast<float>(random * s.spread + s.start));
        way->stepLength = static_cast<float>(static_cast<double>(way->count()) * s.step);
        target = way->place();
    }
};

}  // namespace

RERUN_FUNC(jh_PathFollower, Shared, PathFollower);

}  // namespace rerun::world
