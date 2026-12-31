// The trap door on a car's back: a spring holds it shut, or open while something sits in the mount for what comes out of it.
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

constexpr uint8_t kTrapDoor = 14;  // physics::FrameData::tag
constexpr uint8_t kMount = 2;      // rtf_mount +35: the kind of mount above the door

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
};

struct TrapDoorHandler : Func {
    using Func::Func;
    bool open = false;  // +14; +15 is never read
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(open);
    }

    // 0x55860. Only here: what is hung on the car later changes nothing until the car leaves the world and comes back
    void packActive(bool active) override {
        open = false;
        if (!active) return;
        const Pack& car = *pack();
        for (const Ref<Pack>& child : car.children) {
            if (child->shared->hold != 0) continue;
            for (const Ref<Func>& func : car.funcs) {
                const SharedFunc& mount = *func->shared;
                if (mount.className() != "rtf_mount" || mount.data->byte(0x35) != kMount) continue;
                const physics::V3 away = mount.place.position - child->body->place.position;
                if (squared(away) == 0) open = true;
            }
        }
    }

    // 0x55980
    void step() override {
        const double wanted = open ? 2.5 : 0.0;
        for (const Ref<Frame>& part : pack()->frames) {
            physics::Frame& door = *part->body;
            physics::MovingJoint& joint = physics::jointOf(door);
            if (door.body->tag != kTrapDoor || joint.kind() != physics::JointKind::Hinge) continue;
            const physics::SpringGains gains = physics::springGains(3.0, 0.25, {world.stepLength(), physics::kStepRate});
            physics::f32 push = (wanted - joint.angles()[0]) * gains.way - joint.speeds()[0] * gains.speed;
            if (open) push = physics::hingeLoad(door) + push;
            joint.push(&push, 4);
        }
    }
};

}  // namespace

RERUN_FUNC(dwTrapDoorHandler, Shared, TrapDoorHandler);

}  // namespace rerun::world
