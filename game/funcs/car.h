#pragma once
// A car's own function, rtf_car (0x2b1ea8): how it drives is physics::Car; here is what others ask of it, its sounds and its switches
#include <array>
#include <utility>

#include "physics/car.h"
#include "world/note.h"
#include "world/pack.h"
#include "world/picture.h"

namespace rerun::funcs {

class Car;

// hasShieldT at HD 0x21c518. The timer also controls the car's response to a collision, separately.
struct HasShield final : world::Note {
    bool on = false;
    void state(world::StateHash& h) const override { h.add(on); }
};

// 0x28da6c, `isShrunkT`, on a car: something has made it small (dp_CustomCar)
struct IsShrunk final : world::Note {
    bool on = false;  // +c
    void state(world::StateHash& h) const override { h.add(on); }
};

Car* carOf(const world::Pack& pack);  // 0x19e990: null when it is no car
bool shielded(const world::Pack& pack);  // HD 0x400d94: what hits it does nothing
bool standsOnGround(const world::Pack& pack);  // 0x19f7d0: false when it is no car

// What others ask of dp_CustomCar (0x286c08)
class CustomCar : public world::Func {
public:
    using Func::Func;
    virtual void crushed() = 0;  // vtable +24, 0x97650: it falls to pieces, whatever did it
    virtual void burn() = 0;     // +28, 0x97f20: catches fire where its middle is, if it does not burn yet
    virtual std::vector<world::Ref<world::Pack>> pieces() const = 0;  // +2c, 0x98080: one of each of the pieces that it falls to, not yet active
    virtual std::vector<std::string> pieceBatches() const = 0;        // +30, 0x98160: what they are called
    virtual std::string ownWeapon() const = 0;  // vtable +34, 0x97420: `m1_SpecialWeapon`
    void crushed(const physics::V3& speed) {  // vtable +20, 0x973c0: as if it moved so
        physics::V3& own = frame->body->speed.linear;
        const physics::V3 before = std::exchange(own, speed);
        crushed();
        own = before;
    }
};

// How loud and how high a car's sounds are: they follow what it does with a delay (0x1a26b6 to 0x1a2bff)
struct CarSounds {
    std::array<physics::f32, 2> engineVolume, enginePitch;  // +110, +118: the slow and the fast one
    std::array<physics::f32, 2> tyres;                      // +120: slipping, spinning
    physics::f32 start;                                     // +128

    void engine(const physics::Car& car, bool later = false);
    void tyre(size_t which, const physics::Car& car);
    void starting(const physics::Car& car, bool later = false, bool boost = false);
};

class Car final : public world::Func, private physics::CarHost {
public:
    explicit Car(world::World& w) : Func(w) { sought = Sought::Car; }
    using State = physics::CarState;
    struct Shared;

    physics::Car car;
    // dw_toon_controller_1 of its driver, which sets it: the figure's functions are switched with the car's
    world::Weak<world::Func> driver;  // +12c

    bool headlong = false;  // +3c of the shared half: the computer never backs up with it to turn. dp_torpedo sets it (0xab790)

    State state() const { return car.state; }
    const std::string& carrier() const;  // l1 +fc: the batch that brings it back; may be empty
    const physics::V3& ground() const { return car.ground; }  // which way the ground under its wheels looks, 0 without any
    bool holds() const { return car.control.flags & physics::CarControl::kHolds; }

    // 0x19e820 with 0x19e8c0: for so long it does not all go by its driver. `flags` of physics::CarControl; false: a stronger one is in force
    bool takeOver(double seconds, uint8_t priority, uint8_t flags, float power = 1);

    // The later versions' moves (RuleSet::Overdrive): turbos in stock for the display; whether it is in the middle of one, when a smack counts twice
    int turbos() const { return car.stunts.stock; }
    bool inStunt() const { return car.stunts.doing; }
    void throwOver(const physics::V3& way, double seconds, double keeps, bool rolls);  // physics::throwOver with what the later versions show of it
    void protect(double seconds);  // HD 0x287778: a shield
    void heal(double part);  // HD 0x37a650: what a shelf with health gives

    void honk();  // 0x65a40

    void runs(bool on) override;
    physics::Answer contact(const physics::Contact& contact) override;
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    void step() override;
    void show(world::Picture& out) const override;
    void state(world::StateHash& h) const override;

private:
    void shake(physics::Pack& pack, float strong, float weak, float seconds, int rank) override;
    void stoodOn(physics::Pack& pack, physics::Pack& other) override;
    void skid(const physics::Frame& wheel, const physics::TyrePrint& print) override;
    void changes(State to) override;
    void did(physics::Stunt what) override;
    bool throwAway(const physics::Contact& contact);
    bool ram(const physics::Contact& contact);
    bool pushes(const physics::V3& normal) const;
    uint8_t difficulty() const;
    void useSlot(uint8_t to);
    void sound();

    physics::Pose under() const;
    const Shared& data() const;
    uint32_t boosted_ = 0;
    std::vector<world::SeenStunt> bursts_;
    CarSounds sounds_;
    uint8_t slot_ = 0;                                  // +10c: its functions with this number are switched on
    std::array<world::Weak<world::Frame>, 4> under_{};  // whether what the wheels stand on is still there
};

}  // namespace rerun::funcs
