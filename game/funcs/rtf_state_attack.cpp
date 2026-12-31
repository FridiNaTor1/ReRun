// The computer's driver goes after somebody, or away from them when they are the stronger one.
#include <cmath>

#include "funcs/ai.h"
#include "world/behaviours.h"

namespace rerun::funcs {

struct AttackState final : State {
    using State::State;

    void judge(Ai& ai) override {  // 0x1d5e90
        excluded = !ai.enemy;
        if (ai.enemy) score = static_cast<float>(static_cast<double>(data().weight) * ai.enemyScore + score);
    }
    void drive(Order& o) override {  // 0x1d5f20
        const world::Ref<world::Pack> enemy = o.ai.enemy.get();
        if (!enemy || !enemy->active) {
            o.ai.nextChoice = 0, o.wanted = 0;
            return;
        }
        if (world.setup.rules.overdrive()) {  // HD 2ad800, PS2 1dc990
            const auto& pose = enemy->root().place();
            const auto local = physics::pointBack(pose, o.from);
            if (physics::squared(local) < 48 * 48) o.wanted *= 0.5;
            o.target = pose.position + enemy->root().speed().linear * 0.5;
            if (enemy->player && world.eventDifficulty < 0.75f && local.x <= std::abs(local.y * 1.5)) {
                const auto axes = physics::axesOf(pose.turn);
                const auto lead = axes[0] * 10.0 + axes[1] * (local.y > 0 ? 3.0 : -3.0);
                o.target.x += lead.x;
                o.target.y += lead.y;
            }
            o.goal = o.target;
            if (!o.ai.navigation.toward(o, o.target, enemy->player) && !enemy->player) {
                o.ai.giveUp(*enemy, 2);
                o.wanted *= 0.5;
            }
            return;
        }
        if (enemy->damage == 3) o.ai.giveUp(*enemy);
        bool good;
        if (o.ai.superior) {
            good = driveTo(enemy.get(), o);
        } else {
            constexpr double kNear = 24;
            const physics::V3& at = enemy->root().place().position;
            const double z = at.z - o.from.z;
            const physics::V3 d{at.x - o.from.x, at.y - o.from.y, z};
            const double far2 = d.y * d.y + z * z + d.x * d.x;
            physics::V3 way{o.axes[0].x * 16.0, o.axes[0].y * 16.0, o.axes[0].z * 16.0};
            if (far2 < kNear * kNear) {
                const double by = -kNear / (std::sqrt(far2) + 0.0009765625);
                way = {d.x * by, d.y * by, z * by};
                o.wanted = o.wanted * (enemy->player ? 1.25 : 2.0);
            }
            good = driveAlong(way, o);
        }
        if (good) return;
        o.ai.giveUp(*enemy);
        o.wanted = o.wanted * 0.5;
    }
};

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_state_attack, rerun::funcs::State::Shared, rerun::funcs::AttackState);
}
