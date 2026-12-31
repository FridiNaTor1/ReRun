#pragma once
// jh_KOCorralController: a place with a fence around it, for the sheep that live in it
#include <vector>

#include "world/pack.h"

namespace rerun::world {

class Corral final : public Func {
public:
    using Func::Func;
    struct Fence {
        Weak<Pack> pack;
        physics::Pose place;  // when the corral came into the world
    };
    bool on = false;             // +14
    bool whole = true;           // +15: no fence is gone; looked after once a second or so
    std::vector<Fence> fences;   // +18

    bool inside(const physics::V3& point) const;     // vtable +20, 0xdb320: behind all of them
    physics::V3 gap(const physics::V3& from) const;  // 0xdb3b0: where the nearest one stood that is gone; 0 when none is

    void packActive(bool active) override;
    void step() override;
    void drop() override { fences.clear(), Func::drop(); }
    void state(StateHash&) const override;
};

}  // namespace rerun::world
