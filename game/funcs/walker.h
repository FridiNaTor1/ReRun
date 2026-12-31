#pragma once
// What walks on two or four legs in the later versions: sheep, the running target, Megan (rtf_biped; all addresses in here are those of the PS2's program, SLES_515.54).
// To the physics it is one body that rolls on a ball: a force and a torque a step keep it upright, at its height over the ground and at the pace that
// its driver wants. Chest, hips, head and limbs only follow: each step pushes their joints towards a pose (parts/walk.cpp).
//
// What a pack needs to walk (dwSheepSpace, dwRunTarget, dwSheep; a sheep that a weapon lets loose too):
// - rtf_biped, and rtf_ai with states (rtf_state) in the same pack. The planner finds the walker by itself when the pack becomes active or its links
//   change; without a planner it stands where it is.
// - a root with a ball (shape type 3): the only shape that carries it, its contacts end in Walker::contact(). Type 1 (its body) touches nothing here;
//   all others collide as usual. Another function of the pack that wants contacts must have a higher contactOrder, or it hears only of those.
// - limbs under the joint numbers that parts/walk.cpp asks for; those that are missing are left out.
// A state's drive() calls State::driveTo(place, order): Ai::walk() turns that into steer, thrust and reverse, each step anew. Do not write them
// besides; a state that attacks sets order.goal and order.wanted (its speed) or calls driveTo with the victim's place.
// - jump() throws it: State::Flies until it lands, and nothing steers it meanwhile. It wakes up on its ball or throws itself up.
// - Planner: more than 16 off all paths of the arena for half a minute and it is destroyed, whoever let it loose.
// - Contacts with cars push it and count for Ai::against; it hurts nobody. What bursts or bites is the matter of the pack's other functions.
#include <array>

#include "physics/car.h"
#include "world/pack.h"

namespace rerun::world {
struct Herded;
}

namespace rerun::funcs {

class Planner;

// PS2 0x1d3960, 0x1ed010. The sheep carries its gesture even in the hand of the thrower.
struct SheepGesture final : world::Note {
    enum Action : uint8_t {
        None, Wave, Hazard, Pickup, Point, Look, Flap, Fist, Hands, Raise, Hold, OneArm, Cheer, CheerUp, CheerBack,
        Dance, DanceUp, DanceAcross, Signal, Stunned, Fail, FailAgain, Bored, BoredAgain, Count
    };
    Action action = None;
    uint8_t left = 5, beat = 0;
    std::array<uint8_t, Count> rest{};
    world::Weak<world::Pack> who;
    void state(world::StateHash& h) const override {
        h.add(static_cast<uint8_t>(action)), h.add(left), h.add(beat), h.add(who);
        for (uint8_t n : rest) h.add(n);
    }
};

class Walker final : public world::Func {
public:
    using Func::Func;

    struct Shared final : world::SharedFunc {
        using SharedFunc::SharedFunc;
        float topSpeed = 0;   // +34: until its legs are known; and what its driver's wishes are parts of
        float turnRate = 0;   // +38
        float grip = 0;       // +44
        // How it walks; each a factor, most of them around 1
        float nod = 0;        // +50: of the chest with every step
        float pitch = 0;      // +54: how far it leans forward
        float roll = 0;       // +58
        float twist = 0;      // +5c
        float headNod = 0;    // +64: against the chest's
        float headRoll = 0;   // +68
        float apart = 0;      // +6c: the feet; 1 a little, 2 not at all
        float bounce = 0;     // +74
        float height = 0;     // +78
        float gives = 0;      // +7c: to what pushes it
        float armsOut = 0;    // +80
        float elbows = 0;     // +8c
        uint8_t gaits = 0xff;  // +95: a bit for each that it may have
        world::Ref<world::Object> cry;                   // +98: when it is hurt or threatened
        std::array<world::Ref<world::Object>, 2> steps;  // +9c: of its feet
        void load(world::Fields&) override;

        physics::f32 stands;  // +a8: how deep its ball is in the ground then
    };
    Shared& nature() const { return static_cast<Shared&>(*shared); }

    // What its driver wants: here the wheel moves it sideways. Thrust and steer together may be more than 1
    physics::f32 steer, thrust, reverse, tilt;  // +14, +18, +1c, +20
    physics::CarControl control;                // +30
    physics::V3 ground;                         // +24: which way the ground under it looks, 0 without any

    enum class State : uint8_t { Stands = 1, Walks = 4, Flies = 9 };  // +38
    State state() const { return state_; }
    physics::f32 height() const { return height_; }

    // 0x1b8ec0. `way` 0: up; see physics::throwOver
    void jump(const physics::V3& way, double seconds, double keeps, bool rolls);
    void takeOver(double seconds, uint8_t priority, uint8_t flags);  // 0x1c7710 and vtable +20, as Car's

    void runs(bool on) override;
    physics::Answer contact(const physics::Contact& contact) override;  // 0x1ba7a0
    void step() override;                                               // 0x1bb240
    void state(world::StateHash& h) const override;

    double legSpeed() const { return top_; }

private:
    // Its mood decides how it walks (planner +19 and +1a, 0x1ed010)
    enum class Gait : uint8_t { Plain, Bored, Skips, Droops, Stamps, Creeps, Flees, Hurries };
    // What a step of the body hands on to the limbs
    struct Pace {
        physics::V3 slip;    // against the ground, in its axes
        physics::f32 look;   // how far the head turns ahead of it
    };
    struct Limbs;

    Planner* driver() const;
    const world::Herded* herded() const;  // moved by the original's jh_Sheep, which has no legs of its own to move
    Pace push();             // the first half of 0x1bb240
    Pace led(const world::Herded& by);
    void animate(const Pace&, bool led);
    void moods(Planner&);    // 0x1d2cf0 and the cues in 0x1ed010
    Gait gait() const;
    uint32_t turn() const;   // spreads what it does now and then over the steps

    State state_ = State::Flies;
    uint8_t mood_ = 0, moodLasts_ = 0;
    uint8_t leg_ = 0;            // +4b: that stands on the ground
    uint8_t since_ = 0;          // +4c: steps since it does
    physics::f32 phase_;         // +44
    physics::f32 height_;        // +40: how much deeper than it stands
    physics::f32 top_;           // +74: its speed, by the length of its legs
    physics::V3 foot_;           // +78: where that foot stands

    // Since the last step, from contact()
    bool touched_ = false;       // +3d
    uint8_t material_ = 0;       // +4d: the ground's, and 1; 0: none under it
    physics::V3 point_, press_;  // +50, +60
    physics::f32 depth_;         // +5c
    world::Weak<world::Frame> on_;  // +6c
};

Walker* walkerOf(const world::Pack& pack);
void throwOver(world::Pack& whom, const physics::V3& way, double seconds, double keeps);  // PS2 0x1b8ec0: a car, a walker or a thing
// 0x1e4980: whom one that walks looks at: who has just done something to it, its enemy, or what it is after or afraid of. Null: nobody near
const world::Pack* watches(const Planner& planner);

}  // namespace rerun::funcs
