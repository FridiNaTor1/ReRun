#pragma once
// dp_cinder: what has been set on fire. A plane goes slowly through the box around it, from the side where it was hit; behind the plane it is
// ash, and when the plane is through it falls apart. What hangs on it catches fire when the plane comes past
#include "physics/space.h"
#include "world/pack.h"

namespace rerun::funcs {

// 0x90cb0: hangs a copy of `cinder` (a pack with the function) on the victim, if that can burn and does not yet. `at`: seen from the victim.
// `asPart`: it burns with something bigger, which speaks for it
void ignite(world::Pack& victim, const world::Pack& cinder, world::Pack* by, world::Object* weapon, const physics::V3& at, bool asPart, int points);

// Every fire that hangs on it goes out (in jh_Liquid 0x101f80)
void putOut(world::Pack& burner);

class Cinder final : public world::Func {
public:
    using Func::Func;

    bool putOut = false;                    // +18: the plane goes back twice as fast, and nothing falls apart
    // Told by whoever lights it
    bool asPart = false;                    // +16
    world::Ref<world::Pack> by;             // +28
    world::Ref<world::Object> weapon;       // +2c
    int points = 0;                         // +5c

    void packActive(bool active) override;  // 0x92450
    void linksChanged() override { begin(); }
    void step() override;                   // 0x92220
    physics::Answer contact(const physics::Contact& contact) override;  // 0x91560
    void show(world::Picture&) const override;  // 0x90f30
    void drop() override;
    void state(world::StateHash&) const override;

private:
    void begin();   // 0x91e20
    void end();     // 0x91c40
    void spread();  // 0x913d0
    void puff();    // 0x91710
    void crumble();  // 0x919c0
    void finish();
    void tell(world::MessageList& list);
    double edge() const;  // half the way of the plane

    bool ready_ = false, over_ = false;     // +14, +15
    bool burning_ = true;                   // +17: then it turns to ash
    int axis_ = 0;                          // +1c: across the plane
    world::Ref<world::Pack> burner_;        // +20
    world::Ref<world::Pack> heard_;         // +30
    physics::Box box_;                      // +34, +40: around it, a bit smaller
    physics::V3 normal_;                    // +4c: from the burnt side to where it began; both seen from the burner
    physics::f32 way_;                      // +58: of the plane from the middle
    physics::f32 was_;                      // one step ago, for drawing
};

}  // namespace rerun::funcs
