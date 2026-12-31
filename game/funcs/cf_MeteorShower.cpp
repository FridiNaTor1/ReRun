// SP1's meteors: at a command it throws one after another at a ring in the arena.
#include <array>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::array<std::string, 6> chunks;  // +34 to +5c
    int32_t count = 0;                  // +64
    float seconds = 0;                  // +68: for all of them
    V3 target;                          // +6c
    float radius = 0, wider = 0;        // +78, +7c
    float speed = 0;                    // +80
    Ref<Object> begins, spits;          // +84, +8c
    MessageList messages;               // +94
    void load(Fields& f) override {
        const char* names[] = {"m1_chunkA", "m1_chunkB", "m1_chunkC", "m1_chunkD", "m1_chunkE", "m1_chunkF"};
        for (size_t i = 0; i < chunks.size(); i++) f(names[i], chunks[i]);
        f("m1_numChunks", count), f("m1_timeToDisperse", seconds), f("m1_target", target);
        f("m1_radiusConstant", radius), f("m1_radiusVariance", wider), f("m1_chunkVelocity", speed);
        f("m1_activateSound", begins), f("m1_spitSound", spits), f("m1_activeMessages", messages);
    }
};

// 0x2ba784: one shower at a time in an arena
struct Falling final : Note {
    bool on = false;
    void state(StateHash& h) const override { h.add(on); }
};

struct MeteorShower final : Func {
    using Func::Func;
    MessageList messages;  // +14
    bool ready = false;    // +1c
    int32_t thrown = 0;    // +20
    float wait = 0;        // +24

    void load(Fields& f) override {
        Func::load(f);
        f("m0_activeMessages", messages);
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready), h.add(thrown), h.add(wait);
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0xb5ed0
        if (message.kind == MessageKind::Spawned)
            world.after(0, {[](World& w, Object* self, int) {  // 0xb5910
                                auto& shower = *static_cast<MeteorShower*>(self);
                                shower.ready = true, shower.thrown = 0, shower.wait = 0;
                                w.notes.get<Falling>().on = false;
                            }, this, 0});
        else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) begin();
        Func::receive(message, delivery);
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }
    void play(const Ref<Object>& sound) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }

    void begin() {  // 0xb5da0
        bool& falling = world.notes.get<Falling>().on;
        if (!ready || falling) return;
        play(data().begins);
        const Delivery from{pack()->root().place(), pack()->root().speed()};
        world.send(messages, this, &pack()->rootPack()->root(), &from);
        world.send(data().messages, this, &pack()->rootPack()->root(), &from);
        falling = true;
        thrown = 0;
        wait = static_cast<float>(static_cast<double>(data().seconds) / data().count);
        next();
    }

    void next() {  // 0xb5c00
        const Shared& s = data();
        play(s.spits);
        // Somewhere on a circle, nearer to its sides than to its front and back
        const f32 along = std::fabs(funcs::aside(world.random)) * s.radius;
        double x = along, y = std::sqrt(static_cast<double>(s.radius) * s.radius - static_cast<double>(along) * along);
        if (std::fabs(funcs::aside(world.random)) <= 0.5) x = -x;
        if (std::fabs(funcs::aside(world.random)) <= 0.5) y = -y;
        const f32 right = x * s.wider, ahead = y * s.wider;
        shoot({right + s.target.x, ahead + s.target.y, s.target.z});
        if (++thrown < s.count) world.after(wait, {[](World&, Object* self, int) { static_cast<MeteorShower*>(self)->next(); }, this, 0});
        else world.notes.get<Falling>().on = false;
    }

    void shoot(const V3& at) {  // 0xb5960
        const Shared& s = data();
        const auto which = static_cast<size_t>(funcs::whole(std::fabs(funcs::aside(world.random)) * 5.0));
        const Ref<Pack> chunk = world.makeBatch(s.chunks[which]);
        if (!chunk) return;
        const V3 from = worldPoint();
        chunk->setPlace({from, {1, 0, 0, 0}});
        physics::Motion motion;
        motion.linear = at - from;
        physics::normalize(motion.linear);
        motion.linear = motion.linear * static_cast<double>(s.speed);
        constexpr double kPi = 3.14159274101257324f;
        const double turning = funcs::aside(world.random);
        const f32 tilting = funcs::aside(world.random);
        motion.angular = {turning * kPi, tilting * kPi, funcs::aside(world.random) * kPi};
        chunk->setSpeed(motion);
        physics::jointOf(*chunk->root().body).steer(&motion.linear.x, 5);
        chunk->activate();
    }
};

}  // namespace

RERUN_FUNC(cf_MeteorShower, Shared, MeteorShower);

}  // namespace rerun::world
