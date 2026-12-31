#pragma once
// How a car drives: rtf_car (0x2b1ea8). Its wheels don't carry it by themselves: once in a step the car looks at where they touched in the step
// before and makes one force and one turning force for the whole body out of springs, tyres, engine and brakes, all as accelerations.
#include <array>
#include <cstdint>

#include "physics/body.h"
#include "physics/integrator.h"
#include "physics/stunt.h"

namespace rerun::physics {

// From the car's file (l1_rtf_car)
struct CarData {
    f32 topSpeed;               // +34
    f32 steering;               // +38
    f32 engine;                 // +40
    f32 brake;                  // +44
    f32 grip;                   // +48
    f32 lean, squat;            // +4c, +50: turning over by the force to the side, or forward
    std::array<f32, 2> wheel;   // +54 back, +58 front: how fast wheels turn for the way they make
    // Its soft body leans and stretches while it drives. Ways of its front, middle and back
    f32 softFrequency, softDamping;                      // +60, +64
    f32 nod, nodInAir, nodSpeedingUp, nodBraking, nodInTurns;  // +74, +80, +98, +b0, +c8: how much accelerations bend it
    std::array<f32, 3> speedingUp, braking;              // +88, +a0: up
    std::array<f32, 3> swell;                            // +b8: half of the way up and to the left on the ground
    f32 drag;                   // +5c, not in the file: the engine over the top speed (0x19fbb0)
    f32 leans;                  // later versions, +64 there: how much of the pushes its body shows

    static f32 dragOf(f32 engine, f32 topSpeed) { return engine / (topSpeed < 0.125 ? 0.125 : static_cast<double>(topSpeed)); }
};

// Weapons and what else takes a car out of its driver's hands put one of these in force for a while (0x19e820, 0x19e8c0)
struct CarControl {
    f32 power = 1.0;       // +100: of the engine
    uint8_t priority = 0;  // +104
    uint8_t time = 0;      // +105: 15 in a second
    uint8_t passed = 0;    // +106: the same since it began
    uint8_t flags = 0;     // +107
    // The names of 2, 4 and 8 are the original's (0x2b2edc, 0x2b2ec8, 0x2b2eb0)
    static constexpr uint8_t kStiff = 1, kDisableDriving = 2, kDisableStickiness = 4, kDisableFlightStabilizer = 8, kSilent = 0x10, kEndsOnGround = 0x20,
                             kHolds = 0x40,  // goes on as on the ground when its wheels touch nothing, and never spins out
        kNoMarks = 0x80;

    // 0x19e820. A half goes to the even number, in the later versions (`later`) up: PS2 0x1c7710, HD 0x28fbd8
    static CarControl lasting(double seconds, uint8_t priority, bool later = false);
};

// +108, names from 0x2b2cdc
enum class CarState : uint8_t { Spawned, Rest, FromStop, FromCruise, Cruise, Turn, Brake, Spinout, Gallop, Flight, RapidFall };

// HD 0x28d04c. From a wheel slipping on a fixed surface, before the contacts are cleared.
struct TyrePrint {
    V3 at, across, advance;  // across is a unit vector, advance is one step in the road plane
    f32 depth;
};

// What a car asks of the world while it drives
class CarHost {
public:
    virtual ~CarHost() = default;
    // 0x192630: the pad of the player whose car this is, if it is one
    virtual void shake(Pack& car, float a, float b, float seconds, int kind) = 0;
    // A wheel stands on another car: 0x1a0389, a flattened one is destroyed
    virtual void stoodOn(Pack& car, Pack& other) = 0;
    virtual void skid(const Frame& wheel, const TyrePrint& print) = 0;
    virtual void changes(CarState to) = 0;  // 0x19fb20, before the state is the new one
    virtual void did(Stunt) {}              // one of the later versions' moves has begun
};

// What a step of a car depends on besides the car
struct CarStep {
    StepTime time;
    uint32_t ticks = 0;          // 0x2be42c: 120 in a second
    V3 up, gravity;              // 0x2bed5c, 0x2bed38
    const Materials* materials = nullptr;
    bool player = false;         // pack +7e bit 4
    uint8_t difficulty = 0;      // 0x192700: of the player, or for all computer cars; 0 to 2
    float traction = 1;         // Overdrive computer driver, set from the match difficulty and current power
    bool boss = false;          // Planner::boss of who drives it
    bool wheelsLocked = false;   // the pack's damage is 4: its wheels are not turned any more
    float beatCount = 0, beatStrength = 0;  // 0x2cb330, 0x2cb334
    bool beatPlays = false;                 // 0x2cb341
    unsigned beatPulse = 0, beatHalves = 0;  // PS2 0x32e482, 0x32e485
    bool seen = false;  // a player's camera has it in view
    bool stunts = false;  // the match is played with the later versions' moves
    bool shoots = false;  // its driver pulls the trigger of what it has picked up
    const Q4* camera = nullptr;  // how the camera that follows it is turned
};

class Car {
public:
    CarData data;
    Frame* frame = nullptr;

    // What the driver wants, a person or the computer (+18 to +28)
    f32 power = 1.0;            // +18: helps computer cars that are behind
    f32 steer, thrust, reverse;  // +1c, +20, +24
    f32 tilt;                    // +28
    StuntWish wish;

    struct Wheel {
        Frame* frame = nullptr;  // +e0
        f32 height;              // +30: how far it is pushed in
        f32 angle, speed;        // +40, +50
        uint8_t mark = 0;        // +130: it leaves a mark on the ground; ticks
        // Since the last step, from contact()
        uint8_t material = 0;    // +60: the ground's, and 1; 0: touches nothing
        bool edge = false;       // later versions: the deepest contact is on an edge or corner
        V3 point;                // +64: of the deepest contact
        f32 depth;               // +70
        V3 press;                // +a4: normals times depths of all contacts
        V3 arm;                  // later rules: from the car to where its middle stands on each contact, by weight
        f32 weight;              // later rules: of all contacts together
        Frame* on = nullptr;     // +f0: nothing for ground that never moves. The world has to clear it when that frame ends.
        // Later rules: how it hangs on its springs, from its place on the car, and how fast it goes there. Only to be seen: a wheel's
        // frame does not push back on the car (FrameData::kLight), so nothing in the match goes by this
        Pose hangs, hung;        // now and a step ago
        Motion swings;
    };
    bool springs = false;        // its wheels are to be seen as they hang
    // Where a wheel is to be seen, now or a step ago. False: where its frame is
    bool hanging(const Frame& wheel, Pose& now, Pose& before) const;
    std::array<Wheel, 4> wheels;  // bit 0: front, bit 1: left
    static constexpr int kFront = 1, kLeft = 2;

    f32 steering;                // +2c
    V3 ground;                   // +d4: which way the ground under its wheels looks, 0 without any
    CarState state = CarState::Spawned;
    uint8_t since = 0;           // +109: time in the state; its unit depends on the state
    uint8_t sliding = 0;         // +10a
    uint8_t braking = 0;         // +10b
    bool touches = false;        // +10d: any part of it has a contact
    CarControl control;
    Stunts stunts;               // means something only in a match with them

    void activate(bool on);      // 0x19f8f0: also looks for its wheels
    bool set(const CarControl&);  // 0x19e8c0: false: a stronger one is in force
    Answer contact(const Contact&, const V3& up, bool later = false);  // 0x19eac0
    void step(const CarStep&, CarHost&);  // 0x19fcb0

    static constexpr uint8_t kWheelFrame = 4;  // FrameData::tag
    static constexpr uint8_t kWheelShape = 3;  // Shape::type

    // What it sounds like after a step
    struct Noise {
        f32 drive;             // engine
        bool starts = false, slips = false, spins = false, silent = false;
    } noise;

private:
    void stunt(const CarStep& s, CarHost& host, bool stands);
    // What stands under its wheels (HD 0x28a100 to 0x28a918)
    struct Footing {
        Axes way;  // its own axes with the roof turned to the ground's normal
        V3 normal;  // sum of wheel pressures, normalised before the Xbox suspension calculation
        V3 arm;    // from the car to the middle of where it stands
        f32 deep;  // how far the wheels are pushed in, 0: at rest
        Motion under;
        bool face = false;  // at least one wheel stands on one
    };
    Footing footing();
    void drives(const CarStep& s, CarHost& host, const Footing& on, const Materials::Material& floor, double drive, double brake, double sticks, CarState next, std::array<bool, 4>& slides);
    void standsOn(const Contact& c, const V3& up);
    bool steerInAir(const CarStep& s, double drive);
    void level(const CarStep& s);
    void lean(std::array<V3, 3> by, double nod, uint8_t level);
    void leanLater(const CarStep& s);
    double turnsPerWay(const CarStep& s, double drive, double brake, double sticks) const;
    void swingWheels(const CarStep& s, double turns);
    void forgetContacts();
};

// The body may not go against the ground faster than that: four points round it are held back (0x1b80a0). And the car's own forces.
class CarForce final : public Constraint {
public:
    static void add(Frame& frame, const Motion& force, const V3& normal, double leastSpeed);
    void addForces(const StepTime& time) override;  // 0x1b8550
    const Motion* steady() const override { return &force_; }
    bool acts(const Pack& pack) const override { return frame_->pack == &pack; }

    // For the tests
    const Motion& force() const { return force_; }
    const Axes& axes() const { return axes_; }
    double gain() const { return gain_; }

private:
    CarForce(Frame& frame, const Motion& force) : frame_(&frame), force_(force) {}
    Frame* frame_;   // +08
    Motion force_;   // +14
    Axes axes_;      // +2c: z the normal
    f32 least_;      // +50
    f32 gain_;       // +54
    std::array<bool, 4> presses_{};  // the later versions: which of the four points press
};

double yieldAt(const Frame& frame, const V3& way, const V3& arm);  // 0x1c05a0: speed for a push of 1

}  // namespace rerun::physics
