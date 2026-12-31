// The sparks where a bullet hits: a flame that jumps up, turns, falls back again and is gone
#include "funcs/chance.h"
#include "funcs/pull.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct FxShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float turning = 0, turningSpread = 0;  // +34, +38
    physics::V3 size;                      // +3c to +44
    float waitSpread = 0, wait = 0;        // +48, +4c
    float time = 0;                        // +50
    world::Ref<world::Object> sound, startSound, stopSound;  // +54: nobody asks for it; +5c, +64
    void load(world::Fields& f) override {
        f("m1_flameTurnSpeed", turning), f("m1_flameTurnOffset", turningSpread);
        float x = 0, y = 0, z = 0;
        f("m1_flameOnScaleX", x), f("m1_flameOnScaleY", y), f("m1_flameOnScaleZ", z);
        size = {x, y, z};
        f("m1_flameWaitOffset", waitSpread), f("m1_flameWaitTime", wait), f("m1_flameOnTime", time);
        f("m1_flameSound", sound), f("m1_flameStartSound", startSound), f("m1_flameStopSound", stopSound);
    }
};

class BulletFX final : public world::Func {
public:
    using Func::Func;

    void load(world::Fields& f) override { f("m0_flameOnMessages", on_), f("m0_flameOffMessages", off_); }
    void drop() override {
        on_.clear(), off_.clear();
        Func::drop();
    }
    void receive(const world::Message& message, const world::Delivery& delivery) override {
        if (message.kind == world::MessageKind::Spawned) world.after(0, {call<&BulletFX::begin>, this, 0});
        Func::receive(message, delivery);
    }

private:
    const FxShared& data() const { return static_cast<const FxShared&>(*shared); }

    template <auto Step>
    static void call(world::World&, Object* self, int) { (static_cast<BulletFX*>(self)->*Step)(); }

    void begin() {  // 0xb1c40
        const FxShared& s = data();
        if (!packInactive) tell(s.startSound, on_);  // 0xb18a0
        if (physics::SoftBody* body = world.space->softBodies().bend(*frame->body->children.front()))
            pullToSize(world, *body, s.size, s.time, s.wait, 4);
        world.after(0, {call<&BulletFX::turn>, this, 0});
        world.after(s.time + 0.1f, {call<&BulletFX::end>, this, 0});
    }
    void turn() {  // 0xb17f0
        for (const int signal : {1, 2}) pack()->setSignal(signal, physics::f32(aside(world.random) * data().turningSpread + data().turning).value());
    }
    void end() {  // 0xb1b70
        if (packInactive) return;
        tell(data().stopSound, off_);  // 0xb1970
        if (physics::SoftBody* body = world.space->softBodies().bend(*frame->body->children.front())) spring(*body, {500, 30});
        const physics::f32 wait = aside(world.random) * data().waitSpread + data().wait;
        world.after(wait.value(), {call<&BulletFX::gone>, this, 0});
    }
    void gone() { pack()->setDamage(5); }  // 0xb17d0

    void tell(const world::Ref<Object>& sound, world::MessageList& list) {
        if (const auto* one = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
        const world::Frame& root = pack()->root();
        const world::Delivery from{root.place(), root.speed(), frame.get(), this};
        world.send(list, this, frame.get(), &from);
    }

    world::MessageList on_, off_;  // +14, +1c
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(cf_BulletFX, rerun::funcs::FxShared, rerun::funcs::BulletFX);
}
