// One of the later versions' animals runs away from whom it fears (PS2 0x35ec40; addresses are the PS2's).
#include <cmath>

#include "funcs/ai.h"
#include "world/behaviours.h"

namespace rerun::funcs {

struct FleeState final : State {
    using State::State;

    void judge(Ai& ai) override {  // 0x2a1eb0: fear counts for it, anger against it
        excluded = !ai.enemy || ai.superior;
        if (!excluded) score = static_cast<float>((static_cast<double>(ai.mood[1]) - ai.mood[0]) * data().weight + score);
    }
    void drive(Order& o) override {  // 0x2a1f00
        const world::Ref<world::Pack> enemy = o.ai.enemy.get();
        if (!enemy || !enemy->active) {
            o.ai.nextChoice = 0, o.wanted = 0;
            return;
        }
        constexpr double kFar = 24;
        physics::V3 way = o.axes[0];
        const physics::V3 there = enemy->root().place().position - o.from;
        bool freely = true;
        if (const double far2 = physics::squared(there); far2 < kFar * kFar) {
            const double far = std::sqrt(far2);
            freely = far >= 12;
            way -= there * ((far / kFar * (0.75 - 2.0) + 2.0) / (far + 0.0009765625));
        }
        driveAlong(way, o, freely);
    }
};

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwStateFlee, rerun::funcs::State::Shared, rerun::funcs::FleeState);
}
