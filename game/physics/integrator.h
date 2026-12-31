#pragma once
// Moves the bodies over a step (0x1d04a0). Things that touch or have joints: an implicit Euler step, solved for all joint accelerations at once by
// Newton's method with a numeric Jacobian (0x1cfa30). Single free bodies go straight (0x1cf6f0, 0x1cf8b0).
#include <functional>
#include <vector>

#include "physics/joints.h"
#include "world/random.h"

namespace rerun::physics {

// A frame while the integrator works on it (0x1cf100)
struct Node {
    Node* parent = nullptr;
    int ways = 0;          // +04
    int equations = 0;     // +08: 0 when somebody else set the acceleration
    bool settled = false;  // +0c: nothing below it is to be solved and nobody feels it; it only follows
    bool second = false;   // +0d: light things, solved after the others
    bool untouched = false;  // +0e
    Frame* frame = nullptr;
    MovingJoint* joint = nullptr;
    Motion speedAtStart;  // +30
    Motion force;         // +48, +54
    JointMemory memory{};  // +60
    // Placing a frame depends on its joint's acceleration and on what it hangs on, and on nothing else that changes within a step. So a trial places
    // only what it moves; for all others the force is put back as placing left it
    bool placed = false, moved = false;  // in this solution at all; in the trial that runs
    Motion forceAtPlace;
    // A rigid child can reuse its turn and the rotated offset in a translation trial.
    Q4 parentTurn;
    V3 offset;
    // When the next trial moves to another joint, put a free root straight back.
    JointMemory base{};
    Motion baseSpeed, baseForce;
    // For the later versions' solver: the way from the parent's middle in the middle of the step, and the joint
    V3 arm;
    JointWays fixed;
};

// What acts between frames within the step: contacts. It adds to the nodes' forces from their places and speeds at the end of the step.
class Constraint {
public:
    virtual ~Constraint() = default;
    virtual void addForces(const StepTime& time) = 0;  // slot 1
    virtual void finish() {}                           // slot 2: the step is solved
    virtual bool acts(const Pack& pack) const = 0;     // on one of its frames
    virtual const Motion* steady() const { return nullptr; }  // the force, when it is the same throughout the step
};

// Packs that touch each other, to be solved together
struct Island {
    std::vector<Pack*> packs;
    std::vector<std::unique_ptr<Constraint>> constraints;  // the original's list from its end to its head

    void forget(const Pack& pack);  // it ends in the middle of a step
};

class Integrator {
public:
    Integrator(world::Random& random, const V3& gravity) : random_(random), gravity_(gravity) {}

    // Free bodies without joints and contacts. False: it is not one.
    bool moveAlone(Pack& pack, const StepTime& time);
    // `resting`: the sleep test of a pack after the step, true when it is asleep (0x1cf5c0); `moved`: the pack has its new place (0x1cea30)
    void solve(const std::vector<Pack*>& packs, std::vector<std::unique_ptr<Constraint>>& constraints, const StepTime& time,
               const std::function<bool(Pack&)>& resting, const std::function<void(Pack&)>& moved, const std::function<void(Pack&, const Pose&)>& setPlace);
    // Puts all frames below in their places without moving them (0x1cf2c0)
    void settle(Frame& root, bool keepFreeRoot = false);

    // For the tests
    void addNodes(Frame& frame, Node* parent);
    std::vector<std::unique_ptr<Node>>& nodes() { return nodes_; }
    void placeNode(Node& node, const StepTime& time, bool again = false) const;  // 0x1dbdb0; `again`: MovingJoint::place()
    static void passForce(Node& node, f32* residual);        // 0x1dbf40

private:
    using Constraints = std::vector<std::unique_ptr<Constraint>>;
    void evaluate(const std::vector<Node*>& group, const f32* accelerations, f32* residual, const Constraints* constraints, const StepTime& time,
                  const f32* trial = nullptr) const;
    void solveGroup(const std::vector<Node*>& group, const Constraints* constraints, const StepTime& time);
    // PS2 0x190bb0, HD 0x2556b0
    void solveLater(const std::vector<Pack*>& packs, const Constraints& constraints, const StepTime& time, const std::function<bool(Pack&)>& resting);
    void addLater(Frame& frame, bool held);  // PS2 0x1900e0
    void findLater(const Constraints& constraints, const StepTime& time, bool first);
    void forcesLater(const std::vector<f32>& accelerations, std::vector<f32>& left, const Constraints& constraints, const StepTime& time);  // PS2 0x190470
    void placeLater(Frame& frame, const StepTime& time);  // PS2 0x179580
    Node* newNode();
    void freeNodes();

    world::Random& random_;
    const V3& gravity_;
    std::vector<std::unique_ptr<Node>> nodes_, spare_;
    // Only while something is solved; they stay so that a step takes no memory
    std::vector<Node*> groups_[2], settled_;
    std::vector<f32> x_, residual_, step_, matrix_;
    std::vector<Frame*> later_;  // each to be solved after what it hangs on
    std::vector<f32> weight_, best_, search_, rest_, eased_, trial_, change_;
};

// Gauss without exchanging rows; the matrix column by column; false when a pivot is 0 (0x1e9d50)
bool solveLinear(int n, f32* matrix, f32* right);

}  // namespace rerun::physics
