#pragma once
// dwVenusFlyTrap (0x52e00 to 0x54900)
#include "physics/soft_body.h"
#include "world/world.h"

namespace rerun::funcs {

class FlyTrap final : public world::Func {
public:
    using Func::Func;

    struct Shared final : world::SharedFunc {
        using SharedFunc::SharedFunc;
        world::Ref<world::Object> chomp, moves;  // +34, +3c
        void load(world::Fields& f) override;
    };
    enum class Doing : uint32_t { Sways, Aims, Snaps, Chews };

    // When it calms down and nods goes by this number, so that they do not all do it at once. The original takes the address of the object for it, which is
    // another one in every match; ours has only its own number, the same on every machine
    uint32_t address = 0;

    void load(world::Fields&) override;
    void loaded() override;
    void runs(bool) override { held_ = {}; }
    physics::Answer contact(const physics::Contact& c) override;
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    void step() override;
    void drop() override;
    void state(world::StateHash& h) const override;

private:
    struct Aim {
        physics::V3 middle, head;        // where the two points shall be
        physics::f32 open = 0.65f;       // of the mouth: signal 1
        physics::f32 roll;               // of the head
        double frequency = 4, damping = 1;
        double stiff = 16;               // of the stem and the head on it; the later versions let go while it follows somebody
        bool moves = false;
        float length = 0, base = 0;      // of half the stem; where it begins on the axis x
    };
    Aim choose();
    void follow(Aim& aim);
    void bite();
    void throwOut(const physics::V3& mouth);
    void followLater(Aim& aim);
    void bend(physics::SoftBody& body, const Aim& aim);
    void turnHead(const Aim& aim);
    void blow(const physics::V3& way, double head, double middle);
    world::Pack* prey(const physics::V3& mouth, float within) const;  // the nearest one that moves, in front of it

    Doing doing_ = Doing::Sways;                 // +14
    physics::f32 when_;                          // +18: when it snaps, is shut, is done
    world::Ref<world::Pack> held_;               // +1c
    physics::V3 goal_;                           // +20
    physics::V3 middle_, head_{1, 0, 0};         // +2c, +38: in the frame
    physics::V3 middleSpeed_, headSpeed_;        // +44, +50
    physics::f32 wakefulness_ = 1.0;             // +5c: how far it looks; blows wake it up
    physics::f32 limpUntil_;                     // +60
};

}  // namespace rerun::funcs
