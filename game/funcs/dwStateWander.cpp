// One of the later versions' animals goes for a walk: to where somebody or something is just now (PS2 0x35ed90; addresses are the PS2's).
// It picks its target once, when the state begins (judge), among everything active: cars, players' ones above all, count for more. The radius and the
// centre in the file are never asked for, the TNT sheep's 8192 neither.
#include "funcs/ai.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

struct WanderState final : State {
    using State::State;

    struct Shared final : State::Shared {
        using State::Shared::Shared;
        void load(world::Fields& f) override {
            State::Shared::load(f);
            // The program reads these and asks for none of them
            float number;
            bool yes;
            std::array<world::Scalar, 2> range;
            for (const char* field : {"m1_toRandomScale", "m1_toTeamScale", "m1_toTeamAlignmentScale", "m1_decrowdTeamScale", "m1_maxRandom"}) f(field, number);
            f("m1_toPlayerScale", yes);
            f("m1_teamRanges", range);
        }
    };

    using V3 = physics::V3;
    V3 target;  // +2c

    void load(world::Fields& f) override {
        State::load(f);
        V3 centre;  // nobody asks for these two either
        float radius;
        f("m0_wanderC", centre), f("m0_wanderR", radius);
    }
    void judge(Ai&) override {  // 0x2a3550
        score = data().weight + score;
        target = {};
    }
    void drive(Order& o) override {  // 0x2a35a0
        if (physics::squared(target) == 0) {
            uint32_t most = 0;
            for (const world::Ref<world::Pack>& ref : world.active) {
                if (ref.get() == &o.pack) continue;
                const uint32_t value = (world.random.next() & 0xf) + (ref->kind() == 6 ? 4 : 0) + (ref->player ? 3 : 0);
                if (value > most) most = value, target = ref->root().place().position;
            }
        }
        driveTo(target, o);
    }
    void state(world::StateHash& h) const override { State::state(h), h.add(target); }
};

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwStateWander, rerun::funcs::WanderState::Shared, rerun::funcs::WanderState);
}
