// The computer's driver fetches something.
#include "funcs/ai.h"
#include "world/behaviours.h"

namespace rerun::funcs {

struct PickupState final : State {
    using State::State;

    void judge(Ai& ai) override {  // 0x1d5be0
        excluded = !ai.prize;
        if (ai.prize) score = static_cast<float>(static_cast<double>(data().weight) * ai.prizeScore + score);
    }
    void drive(Order& o) override {  // 0x1d5c30
        const world::Ref<world::Pack> prize = o.ai.prize.get();
        if (world.setup.rules.overdrive()) o.wanted *= 0.625;  // PS2 1ddd90
        if (!prize || !prize->active) o.ai.nextChoice = 0, o.wanted = 0;
        if (!driveTo(prize.get(), o) && prize) o.ai.giveUp(*prize, 8);
    }
};

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_statePickup, rerun::funcs::State::Shared, rerun::funcs::PickupState);
}
