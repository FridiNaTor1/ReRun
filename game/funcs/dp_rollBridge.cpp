// TR1's rolling bridge (0x88e40): a command rolls it to one side (0) or to the other (1); it comes back after a while, and hears nothing meanwhile.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float seconds = 0, turn = 0;  // +34, +38
    Ref<Object> rolls, back;      // +3c, +44
    void load(Fields& f) override {
        f("m1_disabledTime", seconds), f("m1_rollPosition", turn), f("m1_soundRollBack", rolls), f("m1_soundRollup", back);
    }
};

struct RollBridge final : Func {
    using Func::Func;
    bool rolled = false;  // +14
    void state(StateHash& h) const override { Func::state(h), h.add(rolled); }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Command) {
            if (rolled) return;
            const auto command = static_cast<uint8_t>(static_cast<const Command&>(message).command);
            if (command <= 1) roll(command ? -data().turn : data().turn);
        }
        Func::receive(message, delivery);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void play(const Ref<Object>& sound) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }
    void roll(float to) {  // 0x88d40, 0x88dc0
        play(data().rolls);
        rolled = true;
        pack()->setSignal(1, to);
        world.after(data().seconds, {[](World&, Object* self, int) {  // 0x88cb0
            auto& own = *static_cast<RollBridge*>(self);
            if (own.packInactive) return;
            own.rolled = false;
            own.pack()->setSignal(1, 0);
            own.play(own.data().back);
        }, this, 0});
    }
};

}  // namespace

RERUN_FUNC(dp_rollBridge, Shared, RollBridge);

}  // namespace rerun::world
