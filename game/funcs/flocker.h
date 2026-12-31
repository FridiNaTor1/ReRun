#pragma once
// A swarm (jh_Flocker): each of its packs has one, and knows all of them; jh_WispController leads it
#include <vector>

#include "world/pack.h"

namespace rerun::world {

class Flocker final : public Func {
public:
    using Func::Func;

    std::vector<Weak<Pack>> swarm;  // +34: the targets with its own pack's numbers, itself too
    Weak<Pack> chased;              // +3c
    physics::V3 goal;               // +40: where to, as long as it chases nobody
    physics::V3 middle;             // +4c: of the others

    void packActive(bool active) override;
    void step() override;
    void drop() override;
    void state(StateHash&) const override;

private:
    void begin();
    void go(const physics::V3& way, float urgency);

    bool on_ = false;                               // +14
    float targetFrom_ = 0, targetTo_ = 0;           // +18, +1c: these are squares of distances
    float flees_ = 0, crowdedNear_ = 0, crowded_ = 0;  // +20, +24, +28; +2c and +30, m1_flock*Radius, are never used
    std::vector<Weak<Pack>> cars_;                  // +38
};

}  // namespace rerun::world
