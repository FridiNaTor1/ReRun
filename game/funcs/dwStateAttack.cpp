// What walks in the later versions runs at whom it is angry with (PS2 0x35ec00; addresses are the PS2's)
#include "funcs/ai.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

struct WalkerAttackState final : State {
    using State::State;

    struct Shared final : State::Shared {
        using State::Shared::Shared;
        float radius = 3;  // +4c: how far from the enemy's middle it wants to get
        int32_t mode = 0;  // +50
        void load(world::Fields& f) override {
            State::Shared::load(f);
            f("radius", radius), f("mode", mode);
        }
    };

    void judge(Ai& ai) override {  // 0x29f500: anger counts for it, fear against it
        excluded = !ai.enemy || !ai.superior;
        if (!excluded) score = static_cast<float>((static_cast<double>(ai.mood[0]) - ai.mood[1]) * data().weight + score);
    }
    void drive(Order& o) override {  // 0x29f550
        const world::Ref<world::Pack> enemy = o.ai.enemy.get();
        if (!enemy) {
            o.wanted = 0;
            return;
        }
        const auto& s = static_cast<const Shared&>(data());
        const physics::V3 at = enemy->root().place().position;
        physics::V3 way = o.from - at;
        physics::normalize(way);
        double radius = s.radius;
        if (s.mode == 1) {
            if (!(world.stepCount() >> 2 & 3)) radius *= 3;  // it draws back now and then
        } else if (s.mode) {  // round it
            const physics::f32 x = way.x;
            way.x = way.x + way.y, way.y = way.y - x;
        }
        const physics::V3 to = at + way * radius;
        if (const double left = physics::squared(to - o.from); left < 1) o.wanted = o.wanted * left;
        driveTo(to, o);
    }
};

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwStateAttack, rerun::funcs::WalkerAttackState::Shared, rerun::funcs::WalkerAttackState);
}
