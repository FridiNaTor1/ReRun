#pragma once
// dwSmokeTrail: smoke behind something, a ball of mesh for each step that stays behind, stretched by how fast it went, and shrinks.
// Under the Overdrive rules a cloud for each stretch of its way instead (HD 0x8ac80, world/bursts.h)
#include <array>

#include "physics/space.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

struct SmokeTrailShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    std::string ball;    // +34
    float slows = 8;     // +3c
    float scale = 1;     // +40
    float cover = 0.65f;  // +44: signal 15 while it is drawn
    void load(world::Fields& f) override;
};

class SmokeTrail final : public world::Func {
public:
    using Func::Func;
    void runs(bool on) override;
    bool early() override;
    void showEarly(world::Picture& picture) const override;
    void drop() override;
    void state(world::StateHash& h) const override;

    struct Puff {  // 0x34 bytes, +18: the newest first
        physics::Pose place;
        physics::V3 speed;    // +1c
        physics::V3 stretch;  // +28: along its own axes
        bool none = false;    // turn.w 2: for a step whose picture was left out
    };
    static constexpr int kPuffs = 16;
    std::array<Puff, kPuffs> puffs;
    int count = 0;       // +358
    int first = -1;      // +35c: those before it have gone out; -1: not in the world's early list
    uint32_t next = 0;   // +360: the step up to which it is
    world::Ref<world::Pack> ball;  // +14

private:
    void update(bool leftOut);
    bool clouds();
    physics::V3 clouded_;  // HD +14: up to here its way has its clouds
    uint32_t made_ = 0;  // for the drawing: which of all its puffs is the newest
};

}  // namespace rerun::funcs
