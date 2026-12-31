#pragma once
// What acts on bodies within a step besides their joints, and the islands of bodies that are solved together for it.
#include <array>
#include <memory>
#include <span>

#include "physics/body.h"
#include "physics/integrator.h"

namespace rerun::physics {

struct ContactPoint {
    V3 place;
    f32 depth;
    f32 target;  // they are to part with this speed
    // Later versions: each body has its own point, seen from its frame and shortened (PS2 0x168820, HD 0x221be0)
    V3 armA{}, armB{};
};

// Up to three points in which two bodies push each other apart and rub (0x1b86d0)
class ContactForce final : public Constraint {
public:
    static constexpr size_t kMost = 3;

    // `fast`: they meet faster than 6. Frames that are fixed to their parents pass it on to those.
    static void add(Frame& a, Frame& b, std::span<const ContactPoint> points, const Axes& axes, double friction, bool fast, bool later = false);
    void addForces(const StepTime& time) override;  // 0x1b8310
    bool acts(const Pack& pack) const override { return a_->pack == &pack || b_->pack == &pack; }

    // For the tests
    struct Point {
        f32 stiffness, rub, target;  // +50, +5c, +44
        V3 armA, armB;               // +94, +b8
        f32 press = 0, slope = 0;    // PS2 +68, +74: the line on which its push was last
    };
    std::span<const Point> points() const { return {points_.data(), count_}; }
    const Axes& axes() const { return axes_; }
    double twist() const { return twist_; }
    const Frame& first() const { return *a_; }
    const Frame& second() const { return *b_; }

private:
    ContactForce(Frame& a, Frame& b) : a_(&a), b_(&b) {}
    void addLater(const StepTime& time);

    Frame *a_, *b_;
    std::array<Point, kMost> points_{};
    size_t count_ = 0;
    Axes axes_;
    f32 twist_;  // +68: against turning on the spot
    bool later_ = false;

    // What each point adds, as found last: it depends on the speeds of the two frames alone, and a trial moves few of them
    struct Added {
        V3 force;
        std::array<double, 2> turnA, turnB;  // x, y in a register
        f32 turnAz, turnBz;
    };
    std::array<Added, kMost> added_;
    bool known_ = false;
};

// The same force over the whole step (0x1bfd40)
class Push final : public Constraint {
public:
    static void add(Frame& frame, const Motion& force);
    void addForces(const StepTime& time) override;  // 0x1bf250
    const Motion* steady() const override { return &force_; }
    bool acts(const Pack& pack) const override { return frame_->pack == &pack; }

private:
    Push(Frame& frame, const Motion& force) : frame_(&frame), force_(force) {}
    Frame* frame_;
    Motion force_;
};

// Brings a frame towards a speed over the whole step: a force and what slows it down in the measure in which it has that speed (0x1bf290)
class Drag final : public Constraint {
public:
    Drag(Frame& frame, const Motion& force, f32 linear, f32 angular) : frame_(&frame), force_(force), linear_(linear), angular_(angular) {}
    static void add(Frame& frame, const Motion& speed, float rate);  // 0x1bf4f0: `rate` of what is missing in a second
    void addForces(const StepTime& time) override;                   // 0x1bf1a0
    bool acts(const Pack& pack) const override { return frame_->pack == &pack; }

private:
    Frame* frame_;
    Motion force_;          // +14
    f32 linear_, angular_;  // +2c, +30: times its speed
};

// 0x281ffc between two frames, 0x282008 between a frame and a place in the world
class SpringForce final : public Constraint {
public:
    static void add(const Spring& spring);
    void addForces(const StepTime& time) override;  // 0x1bf8c0, 0x1bfc30
    bool acts(const Pack& pack) const override { return a_->pack == &pack || (b_ && b_->pack == &pack); }

private:
    SpringForce(Frame& a, Frame* b) : a_(&a), b_(b) {}
    static void addLater(const Spring& spring);
    Frame *a_, *b_;     // +08, +0c
    V3 armA_, armB_;    // +14, +20: from the frames' middles; without b its place in the world
    V3 rest_;           // +2c: between two frames how far apart, else the force that is always there
    f32 way_, speed_;   // +38, +3c
    bool later_ = false, taut_ = false;  // PS2 +5c
    V3 along_;                           // PS2 +48
};

bool isFixed(const Frame& frame);                // 0x1a5390: nothing that happens to it moves it
void shortenArm(const Frame& frame, V3& arm);    // 0x1b8230: no lever so long that the body would whirl
V3 speedAt(const Frame& frame, const V3& point);  // 0x1a5ac0
std::shared_ptr<Island> islandFor(Frame& frame);  // 0x1d9d70: of what it hangs on; null when that can't move
const FrameData& wholeBody(const Frame& frame);  // 0x1a5470: the top frame's, with what is bundled there

}  // namespace rerun::physics
