#pragma once
// dwFireBallHack: the fire of torches, lava and cinders. Balls of mesh that rise, grow and shrink by their film; all of it goes by the time alone
#include <limits>

#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

struct FireShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    physics::V3 offset;                  // +4c: up to so far to the sides at the top; z: turns
    float speed = 0, height = 0;         // +58: lives in a second, +5c
    float distance = 0;                  // +60: from column to column
    int32_t points = 0, columns = 0;     // +64, +68
    std::string ball;                    // +6c
    float scale = 0, width = 0;          // PS2 +4c, +50 instead of the film
    void load(world::Fields& f) override;
};

class Fire final : public world::Func {
public:
    using Func::Func;
    uint32_t chance = id << 7;  // which random numbers; the original takes the function's address
    void runs(bool on) override;
    void step() override;
    void drawn() override;
    uint32_t lastDraw = 0;  // PS2 +1c in ticks, for pictures only
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    void drop() override;
    void show(world::Picture& picture) const override;
    void state(world::StateHash& h) const override;

    world::Ref<world::Pack> ball;  // +1c
    float began = 0;               // +20
    float ends = 0;                // +24: from then on no new ones come
    static constexpr float kNever = std::numeric_limits<float>::max();
};

}  // namespace rerun::funcs
