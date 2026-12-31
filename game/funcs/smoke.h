#pragma once
// dwSmokeExplode: the cloud of an explosion, balls of mesh that fly apart, turn, swell and shrink again
#include <array>

#include "physics/space.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

struct SmokeShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float scale = 1;     // +34
    bool stalk = false;  // +38: also one that rises from the middle; in the air there always is
    std::string ball;    // +3c
    void load(world::Fields& f) override;
};

class Smoke final : public world::Func {
public:
    using Func::Func;
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    void runs(bool on) override;
    void step() override;
    void drop() override;
    void show(world::Picture& picture) const override;
    void state(world::StateHash& h) const override;

    struct Puff {  // 0x3c bytes, +18
        physics::Pose place;
        physics::f32 size;     // +1c
        physics::V3 speed;     // +20
        physics::V3 turning;   // +2c
        bool flat = false;     // +38: goes along the ground, and its size its own way
    };
    static constexpr size_t kPuffs = 26, kRing = 12;
    std::array<Puff, kPuffs> puffs;
    world::Ref<world::Pack> ball;  // +14

private:
    void begin(const world::Delivery& delivery);
};

}  // namespace rerun::funcs
