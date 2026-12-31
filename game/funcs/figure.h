#pragma once
// The driver that one sees in a car (dw_toon_controller_1, 0x286bf0): arms, head and legs are bodies on joints, and in every step each joint is pushed
// towards a pose. The pose comes from how the car moves, from the music's beat, and from what the driver has just seen or done (world::DriverCues):
// one of 24 things that it can do. Its random numbers and its weight are part of the game, so it lives in every car on every machine.
#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "funcs/car.h"
#include "funcs/planner.h"
#include "world/pack.h"

namespace rerun::funcs {

// Where a hand (seen from its shoulder) or the body is to go, 0x44 bytes
struct PlaceGoal {
    physics::V3 place;             // +0
    physics::Q4 turn;              // +c
    physics::Motion speed;         // +1c, +28: that it has there
    physics::f32 weight;           // +34: what comes later in a step and is not stronger leaves it alone
    physics::f32 seconds, damping;  // +38, +3c: of the spring there
    bool fromShoulder = true;      // +40; else in the car's seat
    bool fromRest = true;          // +41: `place` and `turn` are as seen from how the arm hangs; else from the seat
    bool onWheel = false;          // +42
};
// Which way the head or a leg is to look, 0x2c bytes
struct TurnGoal {
    physics::Q4 turn;              // +0
    physics::V3 speed;             // +10
    physics::f32 weight;           // +1c
    physics::f32 seconds, damping;  // +20, +24
    bool fromRest = true;          // +29: as seen from its own rest; else it keeps its way when the body turns
};
struct FigurePose {
    FigurePose();                    // 0x69480
    std::array<PlaceGoal, 2> hands;  // +0, +44: right, left
    PlaceGoal body;                  // +88
    TurnGoal head;                   // +cc
    std::array<TurnGoal, 2> legs;    // +f8, +124: right, left
};

struct Moment;

class Figure final : public world::Func {
public:
    using Func::Func;
    static constexpr size_t kActions = 24;

    struct Shared : world::SharedFunc {
        using SharedFunc::SharedFunc;
        physics::V3 handOnWheel{0.0625, 0.125, 0};  // +34 `steer_hand_lc`: where the left hand holds the steering wheel
        float headGain = 0.03125f;                 // +40 `accHeadGain`: how much the head gives way to accelerations
        float shiftGain = 0.0078125f;              // +44 `accShiftGain`: and the body
        float mostAside = 0.125f, mostDown = 0.125f;  // +48, +4c
        float leanGain = 0.5f;                     // +50 `turnLeanGain`
        physics::V3 relaxed;                       // +54 `relaxedPitch`: angles of body, hips and knees; (0 0 0): found out from how it was made
        int32_t character = -1;                    // +60: whose voice it has
        // From its skeleton, when it first sits somewhere
        physics::f32 reach, upperArm;              // +64, +68
        void load(world::Fields&) override;
    };
    Shared& nature() const { return static_cast<Shared&>(*shared); }

    // 0x6adc0: says one of its lines (0 to 9), unless it has said something in the last 8 seconds. `chance` for each camera; below 1 only near a player's
    // business, from 2 on in front of the nearest camera, from 3 on it does not wait for the line before it. `variant` -1: any
    bool say(int line, float chance, int variant = -1);
    void sayNow() { quietUntil = world.time(); }  // +44: it may, whatever it has said
    void fume();                                  // 0x65a70: lines over its head for 0.375 s, sometimes

    world::Weak<Car> car;                // +14
    world::Weak<Planner> planner;        // +18
    Car::State carState = Car::State::Spawned;  // +24: in the step before; 9 at first
    uint8_t action = 0;                  // +25
    uint8_t left = 0;                    // +26: steps that it still has
    bool holds = false;                  // +27: the steering wheel
    bool animated = false;               // +28: the action is one of the pack's animations
    std::array<uint8_t, kActions> rests{};  // +2a: how long each action has to wait, in 128 ticks
    float quietUntil = 0;                // +44
    physics::f32 phase;                  // +48: of its steps, 0 to 1
    physics::f32 height;                 // +4c: over its seat
    FigurePose pose;                     // +50: asked for in this step
    world::Ref<world::Pack> looksAt;     // +1a0
    float fumesUntil = 0;                // +1a4
    uint32_t turns = 0;                  // +1a8: a bit for each action: every other time it is an animation, if there is one
    int32_t beganAt = 0;                 // +1b0: the beat at which the action began
    bool axe = false;                    // +1ad: dp_weaponAxe hangs on its car
    // Honking takes its hand to the horn, throwing over its head: two poses, one after the other (0x6be50, 0x56a90)
    struct Sequence {
        struct Part {
            FigurePose pose;
            physics::f32 until;
            std::optional<std::array<float, 2>> elbows;  // later poses can specify both bends directly
        };
        std::vector<Part> parts;
        float began = 0;
    };
    std::unique_ptr<Sequence> sequence;  // +1c. +20, for one that does not end, is never used

    // The original takes its address in memory for this; here it is the number of the object
    uint32_t spread = id << 7;

    // For what it throws (dwTennisThrower): with which hand, always the left one beside an axe (0x560d0), where that is (0x6a920; null: it has none), and
    // the movement, `way` as its seat sees it
    size_t throwingHand() const { return axe ? 1 : ~(world.ticks() >> 10) & 1; }
    const physics::Frame* hand(size_t which) const;
    void throwing(size_t which, const physics::Q4& way);

    void runs(bool on) override;
    void packActive(bool active) override;
    void linksChanged() override { findCar(); }
    void receive(const world::Message&, const world::Delivery&) override;  // 0x6baa0
    void step() override;                                                  // 0x6cbd0
    void show(world::Picture&) const override;                             // 0x6ac60
    void drop() override;
    void state(world::StateHash&) const override;

private:
    void findCar();
    void feel(world::DriverCues& cues);
    bool act(Moment&);
    void choose(Moment&);                                 // 0x6c630
    void changeTo(uint8_t to, const Moment&);             // 0x6b6d0
    void honk();                                          // 0x6be50
    void beginSequence();                                 // 0x6bc80
    const Sequence::Part* playSequence();                 // 0x6a9e0
    void pushJoints(Moment&, const Sequence::Part*);      // parts/figure_posture.cpp
    bool concernsAPlayer(const world::Pack& root) const;  // 0x6ad40
};

Figure* figureOn(const world::Pack& pack, bool attached = true);

// What one step of a figure goes by, and what it makes of it
struct Moment {
    Figure& self;
    Car& car;
    Planner& planner;
    world::DriverCues& cues;
    world::World& world;
    world::Pack& carPack;               // the one that it sits on
    const physics::Frame &seat, &own, &head;
    const physics::Frame* wheel;        // null: none
    physics::Motion push;               // the acceleration of its own frame
    physics::Axes carAxes, ownAxes;
    physics::f32 reach;                 // Figure::Shared::reach
    std::array<physics::f32, 2> fingers, thumbs;  // angles

    Car::State state() const { return self.carState; }
    FigurePose& pose() const { return self.pose; }
    int32_t halfBeats() const;                                        // the way it is written out in some twenty places
    const world::Pack* target() const;                                // 0x65960
    physics::V3 cameraPlace() const;                                  // 0x66640
    // 0x66f80: the head looks there. Gives back the way there as the figure sees it. `front`: not over its shoulder; `glances`: to the camera now and then
    physics::V3 look(const physics::V3& at, bool front, bool glances) const;
    void face(const physics::V3& way, float weight, float front, bool leans) const;  // 0x670d0: the body turns there
    // 0x66b00, 0x66b80: a hand out that way, `palm` up
    void point(size_t hand, const physics::V3& way, float far, bool fromRest = true) const;
    void point(size_t hand, const physics::V3& way, const physics::V3& palm, float far) const;
    physics::V3 reachTo(const physics::Q4& turn, float far) const;
};

struct FigureAction {
    uint8_t time, rest;                       // Figure::left and rests
    double (*wish)(const Moment&, bool now);  // how much it wants to; `now`: it is at it
    void (*begin)(const Moment&);
    void (*work)(Moment&, uint8_t time);
};
extern const std::array<FigureAction, Figure::kActions> kFigureActions;  // 0x2b9d08

}  // namespace rerun::funcs
