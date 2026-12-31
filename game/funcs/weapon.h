#pragma once
// What all weapons are (rtf_weapon, 0x2b2004), and what they use of each other
#include "world/pack.h"
#include "world/world.h"

namespace rerun::funcs {

class Weapon : public world::Func {
public:
    explicit Weapon(world::World& w) : Func(w) {
        sought = Sought::Weapon;
        switchedOff = true;  // until somebody pulls the trigger
    }

    struct Shared : world::SharedFunc {
        using SharedFunc::SharedFunc;
        float between = 1;                // +34: seconds from shot to shot
        float nearest = 0, farthest = 24;  // +38, +3c: for the computer's choice of a target
        float aside = 1.5f, above = 1.5f;  // +40, +44: how much of a way to the side or up counts
        float tolerance = 4;              // +48
        float shotSpeed = 64;             // +4c
        bool automatic = false;           // +50: shoots as long as it is held; else once, and again when `between` has passed
        bool aims = false;                // +51: turns to its target by itself
        uint8_t name = 0;                 // +52: line 9 + this of the texts (0x1ac750)
        world::Ref<world::Object> picture;     // +54: for the display
        world::MessageList whenFired, more;    // +58, +5c
        void load(world::Fields&) override;
    };
    const Shared& common() const { return static_cast<const Shared&>(*shared); }

    float next = 0;  // +18: when it may fire again. 1e12, 2e12: held; only the release counts

    // vtable +28 and 0x76b30
    struct Ammo {
        enum Kind : uint8_t { None, Count, Time } kind = None;  // None: it does not run out
        float left = 0, start = 0;
    };
    virtual Ammo ammo() const { return {}; }
    virtual void restoreAmmo(float) {}  // unlimited weapons have no stock
    float part() const;                 // what is left of it, 0 to 1; below 0: it does not run out
    virtual int killLine();             // vtable +34: line of the texts that tells of a kill; {killer, victim, weapon} are put in
    virtual double score(world::Pack* target, float wish, float reach);  // vtable +2c: how gladly the computer shoots at it now

    void runs(bool on) override;                // 0x1acd50
    void packActive(bool active) override { chooseSlot(), (void)active; }
    void linksChanged() override { chooseSlot(); }
    void step() override;                       // 0x1ac8f0
    virtual void fire();                        // vtable +20, 0x1acc80
    void state(world::StateHash&) const override;

    world::Pack* holder() const;                // 0x1ac8b0: the car, or who else drives, that has it
    world::Pack* target() const;                // 0x1adf10: whom the driver has chosen for this weapon
    // 0x1ac940: which way to shoot from there to hit it, as both move; speed 0: `shotSpeed`
    physics::V3 aim(const physics::V3& from, const world::Pack& at, float speed) const;
    physics::V3 aim(const world::Pack& at, float speed) const { return aim(worldPoint(), at, speed); }  // 0x1accf0

protected:
    inline void growOut(float seconds);
    inline void shrink(const physics::V3& size, float seconds);

private:
    void chooseSlot();
};

void growOut(world::Pack& pack, float seconds);                            // 0xe1610: from nothing to its size, when it is taken
void shrink(world::Pack& pack, const physics::V3& size, float seconds);    // and back, when it is empty
void Weapon::growOut(float seconds) { funcs::growOut(*pack(), seconds); }
void Weapon::shrink(const physics::V3& size, float seconds) { funcs::shrink(*pack(), size, seconds); }

// Part of rtf_planner (0x1ab180), who drives a car: chooses at whom each weapon aims
struct Aimer {
    virtual world::Pack* targetOf(int weapon) const = 0;  // +8c: for the slots 2 and 3; 0x1ad710: null when it is not there any more
protected:
    ~Aimer() = default;
};

// 0x56500: a pack from a batch at that place with that speed, on its way into the world
world::Ref<world::Pack> throwBatch(world::World& world, std::string_view batch, const physics::Pose& place, const physics::Motion& speed, bool active = true);

}  // namespace rerun::funcs
