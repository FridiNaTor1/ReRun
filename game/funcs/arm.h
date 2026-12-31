#pragma once
// An arm of two bones that reaches for a place (jh_Arm, 0x27f3c4). A weapon that a driver holds puts them where its handles are
#include <array>

#include "world/pack.h"

namespace rerun::funcs {

class Arm final : public world::Func {
public:
    using Func::Func;

    struct Shared : world::SharedFunc {
        using SharedFunc::SharedFunc;
        bool right = false;  // +34
        void load(world::Fields&) override;
    };

    physics::Pose target;  // +1c: of its hand in the world; of the point of its hand, when it has a frame there
    bool reaches = false;  // +15: it is near enough

    void receive(const world::Message& message, const world::Delivery& delivery) override;
    void drawn() override;  // 0x10b240
    void state(world::StateHash&) const override;

private:
    void begin();     // 0x10b1a0
    bool find();      // 0x10ae60
    bool ready_ = false;                               // +14
    std::array<world::Weak<world::Frame>, 4> bones_;   // +38 to +44: upper arm, lower arm, hand, and the hand's point, which not all have
    physics::Q4 upper_, lower_;                        // +64, +54
};

}  // namespace rerun::funcs
