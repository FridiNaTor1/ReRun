// The figures that have lost their car run about, away from whoever comes near.
#include <cmath>

#include "funcs/ai.h"
#include "world/behaviours.h"

namespace rerun::funcs {

struct ToonRunner final : State {
    using State::State;

    uint8_t calm = 2;  // +28: 4 after a fright, less each second

    void judge(Ai&) override {  // 0x55af0
        excluded = false;
        score = static_cast<float>(static_cast<double>(data().weight) + score);
    }
    void drive(Order& o) override {  // 0x55e10
        constexpr double kNear = 24;
        physics::V3 way = o.axes[0];
        physics::f32 hurry = 0.75;
        bool freely = false;
        const world::Ref<world::Pack> enemy = o.ai.enemy.get();
        double far2 = kNear * kNear;
        physics::V3 d;
        double y = 0;
        if (enemy && enemy->active) {
            const physics::V3& at = enemy->root().place().position;
            y = at.y - o.from.y;
            const double z = at.z - o.from.z;
            d = {at.x - o.from.x, y, z};
            far2 = d.x * d.x + y * y + z * z;
        }
        if (far2 < kNear * kNear) {
            const double far = std::sqrt(far2), part = far / kNear;
            freely = far < kNear * 0.5;
            hurry = (0.75 - 1.5) * part + 1.5;
            const double by = ((0.75 - 2.0) * part + 2.0) / (far + 0.0009765625);
            const physics::f32 awayY = y * by, awayZ = d.z * by;
            way = {way.x - d.x * by, way.y - awayY, way.z - awayZ};
            if (!calm) {
                calm = 4;
                auto& cues = o.pack.notes.get<world::DriverCues>();
                cues.who = enemy;
                cues.bits |= world::DriverCues::kThreatened;
            }
        } else if (!(world.ticks() & 0x7f) && calm) {
            calm--;
        }
        o.wanted = hurry * o.wanted;
        driveAlong(way, o, freely);
    }
    void state(world::StateHash& h) const override {
        State::state(h);
        h.add(calm);
    }
};

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwToonRunner, rerun::funcs::State::Shared, rerun::funcs::ToonRunner);
}
