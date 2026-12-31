// Tells when its pack is frozen and when it thaws
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    MessageList frozen, thawed;  // +34, +3c
    void load(Fields& f) override { f("m1_startStasisMsgs", frozen), f("m1_stopStasisMsgs", thawed); }
};

struct StasisDispatcher : Func {
    using Func::Func;
    bool frozen = false;  // +14

    void receive(const Message& message, const Delivery& delivery) override {  // 0xf4860
        auto& s = static_cast<Shared&>(*shared);
        if (message.kind == MessageKind::Spawned) {
            frozen = false;
        } else if (message.kind == MessageKind::Command) {
            if (static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) sendSwitch(*this, 1);
        } else if (message.kind == MessageKind::Damage) {
            if (!acts()) return;
            const int state = static_cast<const Damage&>(message).newState;
            if (state == 4) {
                frozen = true;
                world.send(s.frozen, this, frame.get());
            } else if (frozen && state == 0) {
                frozen = false;
                world.send(s.thawed, this, frame.get());
            }
        }
        Func::receive(message, delivery);
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(frozen);
    }
};

}  // namespace
RERUN_FUNC(jh_StasisDispatcher, Shared, StasisDispatcher);
}  // namespace rerun::world
