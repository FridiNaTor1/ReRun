// The arena's voices: plays its sounds one after the other, somewhere on a circle around itself, at random times.
// Not here: the three balls it draws with `m0_debugDraw`, which no arena has set.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string levelBall, nearBall, farBall;  // +34, +3c, +44: batches for the drawing
    void load(Fields& f) override {
        f("m1_debugLevelRRed", levelBall);
        f("m1_debugMinRGreen", nearBall);
        f("m1_debugMaxRBlue", farBall);
    }
};

struct SoundManager : Func {
    using Func::Func;
    float radius = 0;                // +14
    float first = 0;                 // +18: the first sound after up to so many seconds
    float least = 0, more = 0;       // +1c, +20: seconds between two, and up to so many more
    physics::V3 heardWithin;         // +24: x and y, the nearest and the farthest
    MessageList sounds;              // +30
    bool debug = false;              // +38
    bool ahead = false;              // +39: along its own z in place of anywhere around
    void load(Fields& f) override {
        f("m0_levelRadius", radius);
        f("m0_startTime", first);
        f("m0_minDelayTime", least);
        f("m0_randomTime", more);
        f("m0_soundRange", heardWithin);
        f("m0_msgBatch", sounds);
        f("m0_debugDraw", debug);
        f("m0_positionSoundInZ", ahead);
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(sounds);
    }

    // 0x97040
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            for (size_t i = sounds.size(); i > 0; i--) next();
            const double r = world.random.next();
            world.after(static_cast<float>(r * first * 3.051851e-05f), {play, this, 0});
        }
        Func::receive(message, delivery);
    }

    // 0x96eb0: takes a random number, but always the first one of the list (0x96ed6 limits the place to 0), which goes to the end
    Ref<Message> next() {
        if (sounds.empty()) return {};
        world.random.next();
        const Ref<Message> out = sounds.front();
        sounds.erase(sounds.begin());
        sounds.push_back(out);
        return out;
    }

    // 0x96f30. It goes on when the function is switched off
    static void play(World& world, Object* object, int) {
        auto& self = static_cast<SoundManager&>(*object);
        const Ref<PlaySound> message = as<PlaySound>(self.next().get());
        if (!message) return;
        physics::Pose at = self.worldPlace();
        physics::V3 way;
        if (self.ahead) {
            way = physics::axisZ(at.turn);
        } else {
            const double r = world.random.next();
            physics::turnAbout(at.turn, 2, static_cast<float>((r * 6.103702e-05f - 1.0) * static_cast<double>(3.1415927f)));
            way = physics::axisX(at.turn);
        }
        const double radius = self.radius;
        const physics::f32 up = way.z * radius;
        at.position = {way.x * radius + at.position.x, way.y * radius + at.position.y, at.position.z + up};
        if (const auto* sound = as<Resource>(message->sound.get()))
            world.hear(self, {&sound->data, at.position, {}, false, self.heardWithin.x.value(), self.heardWithin.y.value()});
        // 0x96a20
        const double r = world.random.next();
        world.after(static_cast<float>(r * self.more * 3.051851e-05f + self.least), {play, object, 0});
    }
};

}  // namespace

RERUN_FUNC(dp_soundManager, Shared, SoundManager);

}  // namespace rerun::world
