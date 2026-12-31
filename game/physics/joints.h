#pragma once
// The kinds of joints (rt_dof_*) as the integrator sees them. A joint's speeds and accelerations are its own coordinates.
#include <array>
#include <memory>

#include "physics/body.h"

namespace rerun::physics {

// Length of the step and what depends on it. The original sets it to 0 (and the rate too) to put frames in their places without moving them.
struct StepTime {
    f32 seconds;  // 0x2be418
    f32 rate;     // 0x2be41c: 1 / seconds
    bool laterRules = false;  // Overdrive shortens joint travel under hard acceleration.
    bool straight = false;    // its solver asks what a change of the speeds does: every force stays on the line on which it was last
};

constexpr float kStepSeconds = 1.0f / 30.0f, kStepRate = 30.0f;

// A joint's state at the start of the step, then what its kinematics leaves for its residual (axes, arms)
using JointMemory = std::array<f32, 13>;

// What the later versions' solver measures of a joint at the start of a step and keeps throughout it (PS2 slot +54)
struct JointWays {
    V3 arm;     // from the parent's end of the joint to the frame's middle
    Axes axes;  // the ways in the world; a hinge has the first, a universal joint the first two
    V3 held;    // a ball joint: what its damping and spring give at the start
};

class MovingJoint : public Joint {
public:
    MovingJoint(JointKind kind, Frame& frame) : frame_(frame), kind_(kind) {}

    JointKind kind() const { return kind_; }

    bool steer(const f32* own, uint8_t priority) override;
    void stop() override;
    virtual void putAt(const Pose&) {}  // a led joint: there at once, its speeds stay
    void springTo(const Pose&, bool, bool, float, float, uint8_t) override {}
    // Whatever the kind, the frame is taken over
    void setBetween(const Pose&, float, const Pose&, uint8_t priority) override { takeOver(priority); }

    f32* speeds() override { return nullptr; }
    virtual f32* accelerations() { return nullptr; }
    virtual const f32* angles() const { return nullptr; }  // or its way: one for a slide or a hinge, two for the universal kind
    virtual void remember(JointMemory&) const {}  // +50
    virtual void recall(const JointMemory&) {}    // the state that remember() has kept
    // From the accelerations: speeds, way, and the frame's pose and speed; the frame stands at its joint's zero. +48
    // `again`: since the last time neither the accelerations nor the memory have changed, only what the frame hangs on; the joint's own numbers are right
    virtual void place(JointMemory&, const StepTime&, bool again = false);
    // What is left of the force on the joint's ways. +4c
    virtual void residual(const JointMemory&, const Motion& force, f32* out) const { (void)force, (void)out; }
    // The same for the later versions' solver, whose geometry stands still during the step: the start speeds and the accelerations count, nothing moves
    virtual void measure(JointWays&, const StepTime&) const {}                                                      // PS2 +54
    virtual Motion speedFrom(const JointWays&, const StepTime&) const { return {}; }                                // PS2 +4c, against the parent
    virtual void leftOver(const JointWays&, const StepTime&, const Motion& force, f32* out) const { (void)force, (void)out; }  // PS2 +50
    virtual void beginStep(Host&, const StepTime&);  // +34
    virtual void takeFrameSpeed() {}                 // +3c
    Motion acceleration() const override;            // +54: of the frame in the world, without what its own joint does but for the free kinds

protected:
    bool takeOver(uint8_t priority) {
        if (priority < frame_.priority) return false;
        frame_.priority = priority;
        return true;
    }
    Frame& frame_;
    f32 stiffness_ = 0;  // for this step: FrameData's under the later rules

private:
    JointKind kind_;
};

std::unique_ptr<MovingJoint> makeJoint(JointKind kind, Frame& frame);
inline MovingJoint& jointOf(const Frame& frame) { return static_cast<MovingJoint&>(*frame.joint); }

// Way and speed for a spring of that frequency and damping over a step, stable for any step (0x1a7720)
struct SpringGains {
    f32 way, speed;
};
SpringGains springGains(double frequency, double damping, const StepTime& time);
SpringGains springOf(const SpringGains& force, const StepTime& time);  // 0x1a76e0: from accelerations by way and by speed

// 0x53310: the acceleration of such a spring that has so far to go
V3 springPull(const V3& way, const V3& speed, double frequency, double damping);
inline SpringGains springGainsIn(double seconds, double damping) { return springGains(f32(1.0 / seconds), damping, {kStepSeconds, kStepRate}); }  // 0x1a7750
inline V3 springPullIn(const V3& way, const V3& speed, double seconds, double damping) {  // 0x65e70
    return springPull(way, speed, f32(1.0 / seconds), damping);
}
// 0x1a8e00 with 0 at the end: pushes a frame's joint with an acceleration in the world; false: something stronger holds it, or it cannot move so
bool pushInWorld(Frame& frame, const Motion& acceleration, uint8_t priority);
bool pushToSpeed(Frame& frame, const Motion& speed, uint8_t priority);  // 0x1a9960: so that it moves so after this step

// 0x1a96d0: how fast a hinge must turn faster and faster to stay as it is while its parent is pushed about
double hingeLoad(const Frame& frame);

void wakeUp(Frame& frame);  // 0x1a8630 for the pack at the root of what the frame hangs on
void dropEnds(Frame& frame);                  // PS2 0x18f310: from here down the joints of the later versions have no ends any more
void putAt(Frame& frame, const Pose& place);  // 0x1a5c40: only there; what hangs on it and its speed follow with the next step

}  // namespace rerun::physics
