#pragma once
// The seam between the world (game/world) and the physics (game/physics).
// Physics owns what moves: frames, joints, a pack's physical half and the lists of them. The world holds these by
// reference, calls in the order of the original's step (0x1874d0) and answers what comes back through Host.
// `owner` leads back to the world's object; physics never looks at it, it only hands it on.
// The addresses name what each call does in the original.
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "physics/body_data.h"
#include "pita/pack.h"
#include "physics/solid.h"
#include "physics/space.h"

namespace rerun::world {
class Random;
class Frame;
class Pack;
}  // namespace rerun::world

namespace rerun::physics {

struct Frame;
struct Pack;
struct Node;
struct Island;
struct Soft;
class SoftBodies;
class Space;

// rt_dof_*: how a frame may move against its parent. Speeds of a free joint are given in the world.
class Joint {
public:
    virtual ~Joint() = default;
    virtual void setSpeed(const Motion&) {}                          // +18 of its vtable
    virtual void setWay(const Motion&) {}                            // +1c: its angles or way; the free kinds have none
    // `own`: one number for each way the joint can move, ways() of them (free: linear, then angular). False: something stronger holds it.
    virtual int ways() const { return 0; }
    virtual bool push(const f32* own, uint8_t priority) { return (void)own, (void)priority, false; }   // +28: acceleration
    virtual bool steer(const f32* own, uint8_t priority) { return (void)own, (void)priority, false; }  // +2c: the speed to go for
    virtual f32* speeds() { return nullptr; }                        // one for each way
    virtual void stop() {}                                           // +40
    virtual Motion acceleration() const { return {}; }               // +54: what pushed its frame in this step, in the world
    // For rtf_key_frame; only the ball (its turn), the hinge (its angle) and the led joint do something. Nothing when the frame's priority is higher.
    // 0x1d2ba0: a spring towards a pose in the parent, `turn` and `place` say which part of it; both numbers go to 0x1a7720
    virtual void springTo(const Pose& key, bool turn, bool place, float frequency, float damping, uint8_t priority) {
        (void)key, (void)turn, (void)place, (void)frequency, (void)damping, (void)priority;
    }
    // 0x1d3c6d to 0x1d3db0: to the pose at `part` of the way between two, at rest (0x1dfa10 for the turn)
    virtual void setBetween(const Pose& from, float part, const Pose& to, uint8_t priority) {
        (void)from, (void)part, (void)to, (void)priority;
    }
};

// piFrame. Its pose is the one in the world, whatever it hangs on.
struct Frame {
    world::Frame* owner = nullptr;
    Pack* pack = nullptr;
    const pita::Frame* data = nullptr;
    const FrameData* body = nullptr;
    Frame* parent = nullptr;
    std::vector<Frame*> children;  // the order counts: contacts and forces go through it
    std::unique_ptr<Joint> joint;                 // +14
    std::vector<std::unique_ptr<Joint>> under;  // joints that this one stands in for (its +0c): a free body rides fixed on what it hangs on
    Pose pose;        // +20
    Motion speed;     // +3c
    std::shared_ptr<Soft> soft;  // +58: how it bends (soft_body.h); most never do
    std::shared_ptr<std::vector<Shape>> own;  // shapes of its own, instead of FrameData::shapes, as long as something has changed them
    Pose before;      // pose of the step before, for drawing only
    bool jumped = false;   // `before` is no step away: draw at `pose`
    bool active = false;   // +9 bit 0
    bool still = false;    // +9 bit 4
    bool endless = false;  // PS2 +9 bit 7 clear: its joint's ends count no more
    // The physics' own
    bool driven = false;        // +9 bit 1: its speeds come from outside in every step
    bool touched = false;       // +9 bits 2, 3: in a contact in this step
    uint8_t priority = 0;       // +8: who set the acceleration; 0: nobody, the integrator finds it
    Node* node = nullptr;       // +54: only while the integrator works
};

enum class Rest : uint8_t { Awake = 0, Asleep = 4 };  // +7f bits 0 to 2; 1 to 3: on the way there

// The physical half of piPack
struct Pack {
    world::Pack* owner = nullptr;
    const pita::Pack* data = nullptr;
    const PackData* body = nullptr;
    std::vector<std::unique_ptr<Frame>> frames;  // as in the file; the first is the root
    std::vector<Pack*> children;  // +74: what hangs on its frames, in the order of coming
    Pose place;                 // +9c: of the root in the world, or in the frame that it hangs on
    uint8_t kind = 0;           // +79: 6 a car, 7 not in space (screens)
    uint8_t contactClass = 0;   // +7a bits 5, 6
    bool still = false;         // +7e bit 6: belongs to the ground that never moves
    bool added = false;         // +7f bit 3: in the simulation
    bool wanted = false;        // +7f bit 4: the world wants it there; between the two it is on its way in or out
    bool gone = false;          // +7e bits 1 to 3 are 5: destroyed
    Rest rest = Rest::Awake;
    Extent extent;                             // +10: with all that hangs on it
    std::vector<std::unique_ptr<Solid>> solids;  // +80: its own shapes, frame after frame
    bool solidsMade = false;                   // +7e bit 5
    std::unique_ptr<const PackData> own;       // of one that was reshaped
    Space* space = nullptr;
    std::shared_ptr<Island> island;  // +0c: the packs it moves with, only within a step

    Pack() = default;
    ~Pack();
    Pack(const Pack&) = delete;
    Pack& operator=(const Pack&) = delete;

    Frame& root() const { return *frames.front(); }
    bool isRoot() const { return !frames.front()->parent; }  // 0x17de40
};

// What a contact function gets (rtm_collision, 0x2bd9b4); all as seen from `frame`'s side
struct Contact {
    Frame* frame = nullptr;
    Frame* other = nullptr;
    const pita::Object* shape = nullptr;
    const pita::Object* otherShape = nullptr;
    const Shape *form = nullptr, *otherForm = nullptr;  // the same two as physics has them
    uint8_t material = 0, otherMaterial = 0;  // +1c, +1d
    f32 speed;   // +20 they come together with it
    f32 depth;   // +24
    V3 normal;
    V3 point, otherPoint;
    V3 middle;
    bool edge = false;  // later versions: +1f is zero, neither contact point lies within a face
};
// Whether two packs can go on touching after a function has changed something: both there, neither gone, of classes that meet, not made whole
bool stillMeet(const Pack& a, const Pack& b);

// 0x19d690. `along` has the length 1
struct Ray {
    V3 from, along;
    f32 length;
    bool floor = false;      // +30: the plane z = 0 stops it too
    bool onlyFixed = false;  // +31: only packs of the kinds 1 and 2
    std::array<bool, 4> meets{false, false, true, true};  // +35, +33, +34: by contact class
    const Pack* without = nullptr;                        // +38
    f32 thick = 0.125;                                    // gRayExtrudeRadius, 0x2b2b3c; the stunts of the later versions ask with another
    bool later = false;                                   // looks as exactly as the later versions do (HD 0x27e770)
};
struct RayHit {
    enum Kind : uint8_t { Nothing, Body, Floor };
    Kind kind = Nothing;     // +00
    Frame* frame = nullptr;  // +04
    V3 normal;               // +08
    V3 point;                // +14; with nothing met: where the ray began
    f32 way;                 // +20: from the beginning
    V3 surface;              // HD +20, point on the solid including its margin
    bool onFace = false;     // HD +01, distinguishes a face from an edge or corner
};

// A place of a surface near a point
struct Near {
    V3 normal;            // from the surface to the point
    V3 point;             // on the surface
    f32 depth;            // how far the surface is inside the radius that was asked for
    bool onFace = false;  // the point lies over a face, not over an edge or a corner
};

enum class Answer : uint8_t { Go = 0, Ignore = 1, Stop = 2 };  // +1e; not 0: no more functions are asked and the contact does not count (0x1b34a0's worker returns 0 for 1, 3 for 2)

// The world's side
class Host {
public:
    virtual ~Host() = default;
    // The functions at pack+c0 in their order. After each: its answer Ignore ends the asking; and when stillMeet() says no, the answer is Stop.
    // Both packs have to outlive the step, whatever a function does.
    virtual Answer contact(Pack& pack, const Contact& contact) = 0;
    // 0x1b7c10: a contact faster than 12, before it works. Damage (0x1a7c70, for both), shaking pads and the shapes' own messages are the
    // game's part. `impulse`: speed times the mass that takes part. It works at contact.middle.
    virtual void impact(const Contact& contact, float impulse) = 0;
    virtual void woke(Pack& pack) = 0;                               // 0x192100 to every function: asleep or not
    virtual void slept(Pack& pack) = 0;
    // 0x1a73f0: something pushes the frame with a force and a torque; rtm_force to the pack's contact functions
    virtual void pushed(Frame& frame, const Motion& force) { (void)frame, (void)force; }
    virtual void lost(Pack&) {}                                      // 0x1a7890: it has left the world; the original takes it out by damage state 5
    virtual double followed(Pack&, uint8_t id) { return (void)id, 0; }  // a joint that follows a signal of its pack (l1_frame +2c)
};

// A spring for this step between two frames (0x1bf6a0), or, without `other`, between one and a place in the world (0x1bfa70)
struct Spring {
    Frame* frame = nullptr;
    Frame* other = nullptr;
    V3 place, otherPlace;  // in their frames; without `other` the second one in the world
    V3 speed;              // of that one
    float stiffness = 0, damping = 0, length = 0;
    bool onBent = false;   // the places go with the frames' soft bodies
    bool later = false;    // as in the later versions: with a length it brakes along its line only
    bool pulls = false;    // of those: a rope, which does nothing when it hangs loose
};

class Space {
public:
    virtual ~Space() = default;
    BodyAdjustment adjustBody = nullptr;  // set before making the first pack, constant for this match

    // Frames and joints of a new pack, at rest at the origin and in no list. `instance` may be null (made by name).
    virtual std::unique_ptr<Pack> make(const pita::Pack& data, const pita::Instance* instance) = 0;

    virtual void add(Pack&) = 0;     // 0x180460: group, resting state, settle, into the lists
    virtual void remove(Pack&) = 0;  // 0x1a8590, 0x1b6d70: out of all lists, every contact with it forgotten
    virtual void setPlace(Pack&, const Pose&, bool jump = true) = 0;  // 0x17e130: nothing for a pack that hangs on another
    virtual void setPlaceAnew(Pack&, const Pose&) = 0;                // 0x17f4a7: the same for one in the world, which is the last of its lists then
    virtual void setSpeed(Pack&, const Motion&) = 0;                  // 0x17e120, wakes it
    // A received free body's turn is already normalized. Keep its exact bits
    // while placing the children and updating the bounds.
    virtual void correctMotion(Pack&, const Pose&, const Motion&) = 0;
    virtual void wake(Pack&) = 0;                                     // 0x1a8630
    virtual void sleep(Pack&) = 0;                                    // 0x1a8a70
    // At a level's start, before its packs come in: who leaves the room is lost
    virtual void setRoom(const V3& centre, const V3& half, const V3& gravity) = 0;
    virtual void setLaterRules(bool on) = 0;  // contacts as in the versions after the Xbox's (Contacts::laterRules)
    virtual void levelReady() = 0;                                    // 0x189b60: all packs of the level are in; sorts the ground
    virtual void setContactClass(Pack&, uint8_t) = 0;                 // 0x187440: at the end of the step (settleChanges)
    virtual void tell(Pack&) = 0;                                     // 0x1a81c0: its shapes learn its contact class, who hangs on it how it rests
    virtual void fade(Pack&, bool out) = 0;                           // 0x17dd30: at once: touches nothing, or again as its data says
    // It is made of this from now on, with the same frames; whoever calls keeps `data` as long as the pack is there. Not in space yet. 0x182a60, 0x1c1660
    virtual void reshape(Pack&, const pita::Pack& data) = 0;
    virtual void resize(Frame&, const V3& by) = 0;                    // 0x1c1910: its shapes, each axis times that; not its mass
    virtual void reshape(Frame&, std::vector<Shape>) = 0;             // other shapes instead of its own (in 0x1a49e0); restore() ends it
    virtual void restore(Frame&) = 0;                                 // 0x1c08a0: shapes and way to bend as its data has them; as bent as it is
    virtual void renew(Pack&) = 0;                                    // 0x180320: as made; its shapes too, when it is next in space
    virtual void attach(Pack& child, Frame& to, const Pose& place) = 0;  // 0x1b71d0
    virtual void detach(Pack& child) = 0;                                // 0x1b6e50, moves on as a free body
    // Another joint stands in for the frame's own for a while, and then the last one that did so no longer does. Both go on as the frame moves
    virtual void swapJoint(Frame&, JointKind) = 0;  // 0x1a6950
    virtual void swapBack(Frame&) = 0;              // 0x1a69f0: nothing when none does
    virtual bool loosen(Pack&) = 0;                                   // 0x1a69f0, 0x1a6950: one that stands in the world by itself becomes a free body; false: it is one
    virtual void wakeNeighbours(const Pack&) = 0;                     // 0x1b0590: what sleeps within half a metre of it
    virtual void ignore(Pack&, Pack&, double seconds) = 0;            // 0x1b0a90: these two do not touch for a while (a shot and its gun)
    // What is met first. Of a pack that moves only its own shapes count, not those of what hangs on it.
    virtual bool ray(const Ray&, RayHit&) = 0;
    // The surfaces of the arena (packs of the kinds 1 and 2 that never move) within a radius of a point or segment, in the order of the ground's tree (HD 0x27e400)
    virtual std::vector<Near> around(const V3& at, double radius, const V3* from = nullptr) = 0;
    virtual void push(Frame&, const V3& force, const V3& point) = 0;  // 0x1a76a0: recoil
    virtual void push(Frame&, const Motion& force) = 0;               // 0x1a73f0: a force and a torque
    virtual void drag(Frame&, const Motion& speed, float rate) = 0;   // 0x1bf4f0: towards a speed, `rate` of what is missing in a second

    virtual void spring(const Spring&) = 0;  // between collide() and move()

    // The step, in this order (0x1874d0)
    virtual void clock(uint32_t ticks, float now) = 0;  // before anything else: 0x2be42c, 120 in a second; 0x2be434
    virtual void beginStep() = 0;  // every frame keeps its pose as `before`; 0x1a8cd0: joints forget what pushed them
    virtual void collide() = 0;                 // 0x1b34a0, 0x1b02c0, 0x1aa920
    virtual void move() = 0;                    // 0x1d04a0; takes random numbers
    virtual void settleChanges() = 0;           // 0x2b0ae8, 0x186890

    // 0x2be910: packs that can move, in the original's order
    virtual const std::vector<Pack*>& moving() const = 0;

    virtual SoftBodies& softBodies() = 0;  // frames that bend (soft_body.h); their step (0x19ae40) comes before move()

private:
    friend struct Pack;
    virtual void ended(Pack&) = 0;  // out of everything that still knows it
};

// The original's physics
std::unique_ptr<Space> makeSpace(Host& host, world::Random& random, const Materials& materials);

}  // namespace rerun::physics
