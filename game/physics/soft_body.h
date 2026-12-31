#pragma once
// Frames that bend: the original's piWarp (at frame +58). A soft body has some control points, each on a spring to its place at rest.
// Whatever belongs to the frame goes through one function of its place in the frame; the control points give that function's
// coefficients. So a car's body gives way in a crash, a weapon jumps up from its shelf, a wheel gets flat.
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "physics/joints.h"
#include "physics/space.h"

namespace rerun::pita {
struct Frame;
struct Pack;
}

namespace rerun::physics {

struct Frame;
struct StiffPlace;
class SoftBodies;

// Which function (l1_frame +2f) along which axis (+2e). u is the place along that axis, v and w those along the two that follow it.
struct SoftForm {
    enum Kind : uint8_t {
        Straight = 0,    // 4 points: 1, u, v, w
        Curved = 1,      // 7: and u², uv, uw
        Cubic = 2,       // 8: and u³
        Sheet = 4,       // 10: 1, u, u² times 1, v, v²; and w
        Block = 6,       // 27: 1, u, u² times 1, v, v² times 1, w, w²
        Tube = 10,       // 9: 1, u, u² times 1, v, w
        Beam = 12,       // 12: 1, u, u² times 1, v, w, vw
        RoundBlock = 14  // Block with its points on a ball
    };  // 3, 5, 7, 8, 9, 11, 13 exist (0x28104c), but no frame of the disc has them and no code asks for them
    uint8_t axis = 0;
    uint8_t kind = 0;

    bool operator==(const SoftForm&) const = default;
    size_t points() const;  // 0x281010; 0 for those that are not here
};

// Control points, or their speeds, or how far they shall go; in the frame
struct SoftPoints {
    SoftForm form;
    std::vector<V3> at;
};

// How a frame goes with a bent one that it hangs on (FrameData::flags2, bits 0 and 1): bends with it, or stays stiff and takes its place, or
// place and turn
enum class SoftLink : uint8_t { None, Bends, Place, Pose };
constexpr uint8_t kMayBend = 0x20;  // FrameData::flags: it may get a soft body from whoever would like it to have one

struct Box {
    V3 centre, half;
};
// 0x1c0ab0, +b8 and +c4: a box around what is drawn of a frame and of all below it, at rest, and around the box that the file gives it, if any
Box pictureBox(const pita::Pack& pack, const pita::Frame& frame);

// How a frame is bent: the half that all copies of a thing share. The original keeps it in l1_frame.
struct SoftShape {
    V3 centre, half;           // +90, +9c: the box that the points at rest stand about
    SoftPoints rest;           // +104. Points of its own (+b4) could stand there instead of the box's; no frame of the disc has any
    std::vector<f32> inverse;  // after them: from points to coefficients

    static SoftShape of(const pita::Pack& pack, const pita::Frame& frame, const FrameData* body = nullptr);  // 0x1c0ab0
    void setForm(SoftForm form);  // 0x1b6ad0: points at rest and matrix from the box
    std::vector<V3> coefficients(std::span<const V3> points) const;  // 0x199c70
    SoftPoints scaled(const V3& by) const;                       // rest, each axis times that (0x19c1f0 without the setting)
    SoftPoints scaled(const V3& by, const V3& about) const;      // 0x19c270
    SoftPoints growth(const V3& by) const;                       // 0x1a3930: how far to go to be that much as big
    SoftPoints growth(const V3& by, const V3& about) const;      // 0x1a3010
    // 0x19ba10: other points for the same bend, or for changes of it
    SoftPoints convert(const SoftPoints& from, SoftForm to, bool differences) const;
};

V3 evaluate(SoftForm form, std::span<const V3> coefficients, const V3& p);  // 0x199bf0

// Places where a bent thing is and how fast it moves, as functions of a place in the frame (0x19b580)
struct SoftMotion {
    SoftForm form;
    std::vector<V3> places, speeds;  // coefficients
};

class SoftBody {
public:
    SoftBody(SoftBodies& all, Frame& of, std::shared_ptr<const SoftShape> form);
    ~SoftBody();
    SoftBody(const SoftBody&) = delete;
    SoftBody& operator=(const SoftBody&) = delete;

    Frame& frame;
    const std::shared_ptr<const SoftShape> shape;
    SpringGains spring;     // +14
    uint8_t priority = 0;   // +24: of what moves it in this step
    bool keeps = false;     // +1e: keeps the shape that it has: its springs do nothing (a flattened car)
    SoftLink link;          // +1f: how it goes with the one that its frame hangs on, as long as both are bent; as the data has it unless somebody changes it

    SoftForm form() const { return shape->rest.form; }
    bool moving() const { return moving_; }
    SoftPoints points() const { return {form(), points_}; }  // 0x19a700
    SoftPoints points(SoftForm in) const;                    // 0x19bda0
    SoftPoints speeds(SoftForm in) const;                    // 0x19be60
    SoftPoints rest(SoftForm in) const;                      // 0x19be00
    void setMoving(bool on);                              // 0x19a770: to the front of that list; its speeds are lost
    void setPoints(const SoftPoints& to);                 // 0x19bcb0
    // As dwFlagActuator writes them: its points in its own form, and nothing else is told
    void overwrite(std::vector<V3> to) { points_ = std::move(to); }
    void setSpeeds(const SoftPoints& to);                 // 0x19bd30
    void push(const SoftPoints& by, double times);        // 0x19bed0: speeds
    void pullTo(const SoftPoints& to, double frequency, double damping);  // 0x19c300: a step of another spring
    void setSpring(double frequency, double damping);     // 0x1a7720
    void setSpring();                                     // the one that it has as long as nobody gives it another
    void setSwing(double seconds, double damping) { setSpring(f32(1.0 / seconds), damping); }  // 0x1a7750
    void setForce(const SpringGains& force);              // 0x1a7770
    void scale(const V3& by) { setPoints(shape->scaled(by)); }                            // 0x19c1f0
    void scale(const V3& by, const V3& about) { setPoints(shape->scaled(by, about)); }    // 0x19c270
    void grow(const V3& by);                              // 0x1a3a10: with one push to that many times its size
    // 0x1a38c0: a step of another spring towards the shape whose low end, middle and high end are moved so far, the two halves stiff.
    // Only for the form Curved: false for all others, and nothing happens
    bool bendTo(const std::array<V3, 3>& by, double frequency, double damping);
    std::optional<SoftPoints> bent(const std::array<V3, 3>& by, bool differences) const;  // 0x1a3340: that shape, or how far it is from rest
    // 0x1c4b00: where its points have to go, from rest, so that this place of the frame is there in the world; those that are nearest move
    // the most, and those that would push the other way not at all
    SoftPoints toPut(const V3& p, const V3& there);
    void moved() { known_ = false; }
    void touch();                                         // 0x19ad90: it and what bends with it: coefficients are out of date

    // Of a place in the frame, in the world
    const std::vector<V3>& coefficients();  // 0x19a4e0
    V3 at(const V3& p);                     // 0x199a40
    AxesPlace axesAt(const V3& p);          // 0x19a900: with the ways of the frame's axes there, not of length 1

    // For drawing: the coefficients of the step before, and its points then
    std::vector<V3> before, stood;

    template <typename Hash>
    void state(Hash& h) const {
        h.add(form().axis), h.add(form().kind), h.add(moving_), h.add(keeps), h.add(static_cast<uint8_t>(link)), h.add(priority), h.add(known_);
        h.add(spring.way), h.add(spring.speed);
        for (const auto* list : {&points_, &speeds_, &coefficients_})
            for (const V3& v : *list) h.add(v);
    }

private:
    friend class SoftBodies;
    void step();
    bool atRest() const;
    void find();

    SoftBodies& all_;
    std::vector<V3> points_, speeds_, coefficients_;
    // A picture and the next beginStep often need the same pose. Reuse its storage too:
    // making a picture of a saved world must not leave new allocations inside it.
    struct Below {
        const Frame* frame = nullptr;
        Pose before;
        Pose own, parent, drawn;
        V3 at;
        SoftLink link = SoftLink::None;
        bool matches(const Frame& child, const Frame& up, const Frame& hanger) const;
        Pose pose(const Frame& child, const Frame& up, const Frame& hanger);
    };
    std::vector<Below> below_;
    friend std::optional<StiffPlace> placeOnBent(const Frame& frame);
    bool moving_ = false;  // +1c
    bool known_ = false;   // +1d: coefficients_ are right
};

// What a frame holds: its shape, made when it is first asked for, and the body as long as it is bent
struct Soft {
    std::shared_ptr<const SoftShape> shape;
    std::unique_ptr<SoftBody> body;
};

class SoftBodies {
public:
    SoftBodies() = default;
    SoftBodies(const SoftBodies&) = delete;
    SoftBodies& operator=(const SoftBodies&) = delete;

    // The frame's soft body: that it has; `bend`: made if it may bend; `force`: made in any case (0x19add0, its ways 2, 0 and 1)
    static SoftBody* of(const Frame& frame);
    SoftBody* bend(Frame& frame);
    SoftBody& force(Frame& frame);
    void release(Frame& frame);                                  // stiff again
    void bendAsOne(Frame& frame);   // 0x1a4610: it and all below it, as far as they may bend, bend with what they hang on
    void bendAsData(Frame& frame);  // 0x1a4650: no more
    SoftBody& change(Frame& frame, SoftForm form);               // 0x1a3b10
    bool ownShape(const Frame& frame) const;                     // change() has given it one
    void restore(Frame& frame);                                  // of 0x1c08a0: as all others of its kind may bend, and as bent as before
    std::shared_ptr<const SoftShape> shape(Frame& frame);        // keeps what it makes: only within a step
    std::shared_ptr<const SoftShape> seen(const Frame& frame) const;  // the same for a picture, which leaves nothing behind
    static Pose drawnBefore(const Frame& frame);                 // a stiff frame, a step ago

    void hung(Frame& frame);                                     // from 0x1a6c90: it hangs on something else now, and bends with that
    void beginStep();           // for drawing: every body keeps its coefficients, and what hangs stiff on one its place
    void step(uint32_t ticks);  // 0x19ae40; `ticks`: 120 in a second
    // After a step all coefficients are known, as if everything had been drawn: what is on a screen must not change anything
    void endStep(bool forPicture = false);
    const std::vector<SoftBody*>& list(bool moving) const { return lists_[moving]; }  // 0x2bfbe0, 0x2bfbe4; the last one comes first

    void setLaterRules(bool on);

    StepTime time{kStepSeconds, kStepRate};

private:
    friend class SoftBody;
    void places(bool begin);
    std::map<const pita::Frame*, std::shared_ptr<const SoftShape>> shapes_;  // only looked up, never walked through
    std::array<std::vector<SoftBody*>, 2> lists_;
};

// The integrator has moved the frame (0x1cf899, 0x1cfa0d, 0x1d02cd). Whoever puts it somewhere else says nothing, there too: until the
// next move its bent shape stays where it was.
void softMoved(Frame& frame);

// For drawing: where a stiff frame is that goes with a bent one above it, now and a step before; nothing for all others
struct StiffPlace {
    Pose now, before;
};
std::optional<StiffPlace> placeOnBent(const Frame& frame);

// Places of a frame that may be bent or hang on a bent one, in the world. Else they are what its pose gives.
V3 softMiddle(const Frame& frame);                                      // 0x1a6210
AxesPlace softAxes(const Frame& frame);                                 // 0x1a5dd0
V3 softPoint(const Frame& frame, const V3& p);                          // 0x1a58c0
V3 softPointBefore(const Frame& frame, const V3& p);                    // for drawing: where that place was a step ago
V3 middleOf(const Shape& shape);                                       // 0x1c3120: of the box round its points
V3 middleOf(const Frame& frame, const Shape& shape);                   // the same in the world
V3 softPointBack(const Frame& frame, const V3& p);                      // 0x1c5190: the place in it that is there, to 1/32 of a metre
Pose softPose(const Frame& frame, const Pose& p);                       // 0x1a65b0
AxesPlace softAxes(const Frame& frame, const AxesPlace& p);             // 0x1a66d0
void softRay(const Frame& frame, const V3& p, const V3& way, V3& outPoint, V3& outWay);  // 0x1a64c0
V3 softBall(const Frame& frame, const V3& centre, f32& radius);         // 0x1a6790: how large a ball in it is there, on the average
SoftMotion softMotion(const Frame& frame);                              // 0x19b580
V3 softSpeed(const Frame& frame, const V3& p);                          // 0x1a6d60: of a place in the frame, in the world

}  // namespace rerun::physics
