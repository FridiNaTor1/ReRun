#pragma once
// The computer drives a car (rtf_ai 0x2b1e30). rtf_planner says whom it is after; one of its states (rtf_state and what derives from it: functions of
// the same pack) says where to; the way there goes along the paths of the arena.
#include "funcs/path.h"
#include "funcs/planner.h"
#include "world/way.h"

namespace rerun::funcs {

class Ai;

// What a state is asked in each step, on the original's stack at 0x1bb660
struct Order {
    world::Pack& pack;
    Ai& ai;
    physics::V3 from;       // +8
    physics::Axes axes;     // +14
    physics::f32 speed;     // +38: forward
    physics::f32 wanted;    // +3c: how fast it is to go
    physics::V3 target;     // +40: where it is to get to
    physics::V3 goal;       // +4c: where it steers to now
    physics::f32 limit;     // +58: it backs up when the cosine of the angle to the goal is not above this
};

class State : public world::Func {
public:
    using Func::Func;

    struct Shared : world::SharedFunc {
        using SharedFunc::SharedFunc;
        float time = 4;    // +34: seconds until the next choice
        float keeps = 0, fades = 0;  // +38, +3c: fraction of its last score kept when chosen and when passed over
        float weight = 1;  // +40
        float speed = 1;   // +44, PS2 1b85f0
        void load(world::Fields&) override;
    };
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    world::MessageList begins, ends;  // +14, +18: sent when it is chosen, or not any more
    // Set by judge()
    float score = 0;                  // +20
    bool excluded = false;            // +24
    uint8_t wait = 0;                 // +25: choices to come at which a race is left alone, after it found no way

    virtual void judge(Ai&) = 0;      // vtable +20: how much is it for this now
    virtual void drive(Order&) = 0;   // vtable +24

    void load(world::Fields&) override;
    void state(world::StateHash&) const override;

protected:
    // Both false: it does not get there
    bool driveTo(world::Pack* target, Order&);                    // 0x1ac1c0
    bool driveTo(const physics::V3& place, Order&);               // PS2 0x1da8e0: false too when that is far from all paths
    // 0x1ac300: along the paths that lead that way. `freely`: it leaves them at once
    bool driveAlong(const physics::V3& direction, Order&, bool freely = false);

private:
    bool driveTo(world::Way&, world::Func* target, Order&);       // 0x1abea0: a gate or a path
    world::Weak<world::Func> toward_;  // +1c
};

// Overdrive keeps both projections in the planner (PS2 1b7f00, +84).
// Even two drivers after the same target may approach on different roads.
struct Navigation {
    struct Position {
        world::Weak<world::Path> path;
        float part = 0;
    };
    Position here, target;
    world::Weak<world::Path> next;
    uint8_t misses = 0;
    bool changed = false;

    float locate(world::Pack&);
    bool guideFlag(world::World&, const physics::V3& from, const physics::V3& to, physics::V3& goal);
    bool toward(Order&, const physics::V3&, bool unrestricted = false);
    bool along(Order&, const physics::V3&, bool freely);
    void race(Order&, const world::CheckPoint&);
    void state(world::StateHash&) const;

private:
    struct Trip;
    float project(Position&, world::World&, uint8_t mask, const physics::V3&);
    float locate(world::World&, uint8_t mask, const physics::V3&);
    bool toward(Trip, bool unrestricted);
    bool along(Trip, const physics::V3&, bool freely);
    void enter(const physics::V3&);
    bool search(uint8_t allowed);
    bool steer(Trip, bool unrestricted);
};

class Ai final : public Planner {
public:
    // As in the original, where one takes 3 * 64 bytes and they are made one after the other, two for most cars
    explicit Ai(world::World& w) : Planner(w) { turnOf = 3 * w.drivers++; }

    struct Shared final : Planner::Shared {
        using Planner::Shared::Shared;
        float skill = 0;  // +5c: from 0.5 to 2
        void load(world::Fields&) override;
    };

    Navigation navigation;
    world::Weak<State> current;     // +4c
    bool hadEnemy = false;          // +8c
    uint8_t stuck = 0;              // +8e
    int8_t back = 0;                // +8f: below 0 it backs up, above it does not begin to
    uint32_t lastPosition = 0;     // PS2 +f0, rounded cell at the last recovery check
    float nextChoice = 0;           // +90
    // Of one that walks (rtf_biped)
    physics::V3 against;            // PS2 +dc: normals of what it has run into since it last looked
    std::array<int32_t, 3> cell{};  // PS2 +f0: where it was two seconds ago, by the metre
    uint8_t strays = 0;             // PS2 +ea: how long it has been far from all paths
    // The file has room for seven lists; the program sends these three
    world::MessageList whenGone;    // +94: once
    world::MessageList whenEnemy;   // +9c: from the enemy
    world::MessageList whenNoEnemy; // +a0

    float clearance() const;
    bool runsAsCar() const;
    void giveUp(const world::Pack& pack, uint8_t time = 1);  // 0x1bb130: not that one for a while, something else at once

    void load(world::Fields&) override;
    void packActive(bool active) override;                      // 0x1c1f90
    void linksChanged() override;
    physics::Answer contact(const physics::Contact&) override;  // 0x1c2200
    void receive(const world::Message&, const world::Delivery&) override;
    void step() override;                                       // 0x1bb660
    void drop() override;
    void state(world::StateHash&) const override;

private:
    bool lost(world::Pack&);
    void chooseState();          // 0x1c2450
    void change(State* to);      // 0x1c1e50
    float skill() const;         // Shared::skill as 0 to 1
    void drive(Order&);          // pedals and wheel, the second half of the step
    void walk();                 // PS2 0x1b7f00: the step of one that walks
    void walk(Order&);
    void dares();                // HD 0x2291b0: whether it can take on `enemy`, and what that does to its fear
};

// What a pack may use of the paths: SharedPath::flags[3] says what one needs
uint8_t may(world::Pack& pack);  // 0x1aa8b0
// 0x1aad70: Way::aim is the next path or gate on the best way to that gate or path. False: there is none
bool route(world::Way&, world::Pack&, world::Func* to);
// 0x1ab600: the goal lies a bit further along the path that leads to Way::aim, aside for things to pick up and for an enemy in reach
void follow(world::Way&, Order&);

}  // namespace rerun::funcs
