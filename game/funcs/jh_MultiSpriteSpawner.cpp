// From time to time a pack of many small pictures, that begin somewhere near it and fly off (0xfd270): the glitter of the teleporters.
#include <vector>

#include "funcs/chance.h"
#include "funcs/sprite.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Around {
    V3 middle, spread;
};

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string batch;                   // +34
    int32_t count = 0;                   // +3c
    float delay = 0;                     // +40: 0 on the disc, every step
    Around place, speed, turning;        // +44, +5c, +74: of the pack, as seen from here
    Around parts, partSpeeds;            // +8c, +a4: of its pictures
    MessageList messages;                // +bc
    void load(Fields& f) override {
        f("m1_pid", batch), f("m1_count", count), f("m1_delay", delay);
        f("m1_mainLc", place.middle), f("m1_mainLcOffset", place.spread);
        f("m1_mainLinSpeed", speed.middle), f("m1_mainLinSpeedOffset", speed.spread);
        f("m1_mainAngSpeed", turning.middle), f("m1_mainAngSpeedOffset", turning.spread);
        f("m1_subC", parts.middle), f("m1_subCOffset", parts.spread);
        f("m1_subV", partSpeeds.middle), f("m1_subVOffset", partSpeeds.spread);
        f("m1_messages", messages);
    }
};

struct MultiSpriteSpawner final : Func {
    using Func::Func;
    MessageList messages;  // +14
    float last = 0;        // +1c
    void load(Fields& f) override { f("m0_messages", messages); }
    void state(StateHash& h) const override { Func::state(h), h.add(last); }

    void packActive(bool active) override {
        if (active) last = world.time();
    }

    void step() override {
        auto& s = static_cast<Shared&>(*shared);
        if (!(s.delay <= static_cast<double>(world.time()) - last)) return;
        last = world.time();
        if (s.batch.empty() && world.setup.rules.overdrive()) {
            if (!world.onAScreen(frame->place().position, 64)) return;
            const physics::Pose fuse = worldPlace();
            world.bursts.fuse(world, fuse, worldSpeed().linear, s.count);
            return;
        }
        const V3 way = any(s.speed), turn = any(s.turning);
        const physics::Pose here = worldPlace();
        physics::Motion motion;
        motion.angular = rotate(here.turn, turn);
        motion.linear = rotate(here.turn, way);
        const V3 place = point(here, any(s.place));
        std::vector<funcs::Particle> particles;
        for (int32_t i = 0; i < s.count; i++) {
            const V3 at = rotate(here.turn, any(s.parts));
            particles.push_back({at, any(s.partSpeeds)});
        }
        if (const Ref<Pack> made = funcs::burst(world, s.batch, place, particles)) made->setSpeed(motion);
        send(messages, frame.get());
        send(s.messages, frame.get());
    }

private:
    V3 any(const Around& around) { return funcs::aside(world.random, V3(), around.spread) + around.middle; }  // 0xbd040
};

}  // namespace

RERUN_FUNC(jh_MultiSpriteSpawner, Shared, MultiSpriteSpawner);

}  // namespace rerun::world
