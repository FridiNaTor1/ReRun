// The later versions' trails carry a batch with its own size, turn and motion.
#include <algorithm>

#include "funcs/chance.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t most = 0, count = 0;
    std::string batch;
    float size = 0, sizeSpread = 0, growth = 0, growthSpread = 0, change = 0, changeSpread = 0;
    physics::V3 spread;
    physics::Motion speed, speedSpread, acceleration, accelerationSpread;
    bool inherit = false, local = false;

    void load(Fields& f) override {
        f("m1_maxSmoke", most), f("m1_spawnCount", count), f("m1_smokePid", batch);
        f("m1_sC", size), f("m1_CO", spread), f("m1_sCO", sizeSpread);
        f("m1_lV", speed.linear), f("m1_aV", speed.angular), f("m1_sV", growth);
        f("m1_lVO", speedSpread.linear), f("m1_aVO", speedSpread.angular), f("m1_sV0", growthSpread);
        f("m1_lA", acceleration.linear), f("m1_aA", acceleration.angular), f("m1_sA", change);
        f("m1_lAO", accelerationSpread.linear), f("m1_aAO", accelerationSpread.angular), f("m1_sAO", changeSpread);
        f("m1_inheritGsv", inherit), f("m1_initialVLocal", local);
    }
};

struct Trail final : Func {
    using Func::Func;
    struct Puff {
        physics::Pose place;
        physics::Motion speed, acceleration;
        double size, growth, change;
        uint32_t number;
    };
    Ref<Pack> ball;
    std::vector<Puff> puffs;
    uint32_t made = 0;
    bool listed = false;

    void runs(bool on) override {
        if (!on || !world.setup.rules.overdrive()) return;
        const auto& s = static_cast<const Shared&>(*shared);
        if (!ball) ball = world.makeBatch(s.batch);
        if (!listed && ball) world.early.emplace_back(this), listed = true;
    }

    bool early() override {
        const double dt = world.stepLength();
        for (auto& p : puffs) {
            p.place.position += p.speed.linear * dt;
            physics::turnBy(p.place.turn, p.speed.angular * dt);
            p.speed.linear += p.acceleration.linear * dt;
            p.speed.angular += p.acceleration.angular * dt;
            p.size += p.growth * dt;
            p.growth += p.change * dt;
        }
        std::erase_if(puffs, [](const Puff& p) { return p.size <= 0; });
        if (!acts() || !frame) {
            listed = !puffs.empty();
            return listed;
        }
        const auto& s = static_cast<const Shared&>(*shared);
        Random r(id * 0x343fd ^ world.stepCount());
        const auto motion = [&](const physics::Motion& m, const physics::Motion& by) {
            return physics::Motion{funcs::aside(r, m.linear, by.linear), funcs::aside(r, m.angular, by.angular)};
        };
        for (int i = 0; i < s.count && static_cast<int>(puffs.size()) < s.most; ++i) {
            Puff& p = puffs.emplace_back();
            p.number = ++made;
            p.place = worldPlace();
            p.place.position = funcs::aside(r, p.place.position, s.spread);
            p.size = s.size + s.sizeSpread * funcs::aside(r);
            p.speed = motion(s.speed, s.speedSpread);
            if (s.local) {
                p.speed.linear = rotate(p.place.turn, p.speed.linear);
                p.speed.angular = rotate(p.place.turn, p.speed.angular);
            }
            if (s.inherit) p.speed.linear += worldSpeed().linear;
            p.growth = s.growth + s.growthSpread * funcs::aside(r);
            p.acceleration = motion(s.acceleration, s.accelerationSpread);
            p.change = s.change + s.changeSpread * funcs::aside(r);
        }
        return true;
    }

    void showEarly(Picture& out) const override {
        for (const auto& p : puffs) {
            SeenBall& b = out.balls.emplace_back();
            b.ball = &ball->shared->data;
            b.maker = id, b.number = p.number;
            b.place = p.place, b.size = static_cast<float>(std::max(0.0, p.size));
            b.middle = b.place.position, b.end = 128;
        }
    }

    void drop() override { ball = nullptr, puffs.clear(), Func::drop(); }
};

}  // namespace
RERUN_FUNC(jh_SmokeTrail, Shared, Trail);
}  // namespace rerun::world
