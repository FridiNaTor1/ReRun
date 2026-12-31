// Sends its messages again and again, a fixed time apart; the first time that long after it was switched on.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float interval = 0;    // +34: seconds
    MessageList messages;  // +38
    void load(Fields& f) override {
        interval = f.number(0x34);
        messages = f.messages(0x38);
    }
};

struct Timer : Func {
    using Func::Func;
    MessageList messages;  // +14: this copy's own, sent first
    void load(Fields& f) override { messages = f.messages(0x14); }

    Shared& data() const { return static_cast<Shared&>(*shared); }

    // 0x1d65d0
    void runs(bool on) override {
        if (on) world.after(data().interval, {ring, this, 0});
        else world.forget(this);
    }
    // 0x1d6640
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::SetSwitch && static_cast<const SetSwitch&>(message).value == 3) return fire(delivery.from);
        Func::receive(message, delivery);
    }
    // 0x1d66b0
    void fire(Frame* from) {
        send(messages, from);
        send(data().messages, from);
    }
    // 0x1d6550. The next one is set after the messages, whatever they did
    static void ring(World& world, Object* object, int) {
        auto& timer = static_cast<Timer&>(*object);
        if (!timer.acts()) return;
        timer.fire(nullptr);
        world.after(timer.data().interval, {ring, object, 0});
    }
};

}  // namespace

RERUN_FUNC(rtf_timer, Shared, Timer);

}  // namespace rerun::world
