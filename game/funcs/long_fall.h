#pragma once
// jh_LongFallSensor: holds a car in the air above a deep fall, turns it upright and drops it
#include <vector>

#include "world/camera.h"
#include "world/pack.h"

namespace rerun::world {

class LongFall final : public Func {
public:
    using Func::Func;

    // 0xfec40: a place to drop cars at. A car goes for the nearest one, measured flat, if it is near enough
    void addTarget(const physics::V3& point) { targets_.push_back(point); }
    const std::vector<physics::V3>& targets() const { return targets_; }

    void runs(bool on) override;
    void receive(const Message& message, const Delivery& delivery) override;
    physics::Answer contact(const physics::Contact& c) override;
    void step() override;
    void drop() override;
    void state(StateHash& h) const override;

private:
    struct Fall {
        Weak<Pack> car;          // +0
        Ref<Camera> camera;      // +4
        float began = 0;         // +8
        float ends = 0;          // +c: when it is down
        physics::V3 to, from;    // +10, +1c
        bool dropped = false;    // +28
        bool done = false;       // +29
        bool wrecks = false;     // +2a
    };
    bool target(const physics::V3& from, physics::V3& to) const;
    void take(Pack& car);
    void go(Fall& fall);
    void wreck(Pack& car);
    void look(const Fall& fall, Camera& camera, bool still) const;

    std::vector<Weak<Pack>> inner_, outer_;  // +14, +18: cars that touched the two sensors in this step
    std::vector<Fall> falls_;                // +1c
    std::vector<physics::V3> targets_;       // +20
    bool on_ = false;                        // +24
};

}  // namespace rerun::world
