// Sends its messages once it was told so often within some time.
#include <algorithm>

#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t needed = 0;      // +34
    bool different = false;  // +38: whoever has told it already does not count
    float forgets = 0;       // +3c: seconds
    float rests = 0;         // +40: seconds without hearing anything, after it has sent them
    MessageList messages;    // +44
    void load(Fields& f) override {
        f("m1_triggerCount", needed);
        f("m1_uniqueOnly", different);
        f("m1_triggerDecay", forgets);
        f("m1_resetDelay", rests);
        f("m1_completeMsgs", messages);
    }
};

struct TriggerCounter final : Func {
    using Func::Func;
    MessageList messages;         // +14
    bool ready = false;           // +1c
    float hearsFrom = 0;          // +20
    std::vector<uint32_t> heard;  // +24: numbers of the objects that told it, 0 for nobody
    void load(Fields& f) override { f("m0_completeMsgs", messages); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready);
        h.add(hearsFrom);
        h.add(static_cast<uint32_t>(heard.size()));
        for (const uint32_t who : heard) h.add(who);
    }

    void packActive(bool active) override {  // 0xf0a30
        if (!active) heard.clear(), ready = false;
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0xf0ca0
        if (message.kind == MessageKind::Spawned) {
            ready = true;
            hearsFrom = world.time();
        } else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0 && ready && acts() &&
                   hearsFrom <= world.time()) {
            told(delivery.sender ? delivery.sender->id : 0);
        }
        Func::receive(message, delivery);
    }

private:
    void told(uint32_t who) {  // 0xf0b40
        const auto& s = static_cast<const Shared&>(*shared);
        const bool again = s.different && std::find(heard.begin(), heard.end(), who) != heard.end();
        if (!again) {
            heard.push_back(who);
            // The oldest is not the one that is forgotten, but the last (0xf08a0). Nobody is never forgotten if it may be told by one twice
            if (s.different || who)
                world.after(s.forgets, {[](World&, Object* self, int) {
                                            auto& counter = static_cast<TriggerCounter&>(*self);
                                            if (!counter.packInactive && !counter.heard.empty()) counter.heard.pop_back();
                                        },
                                        this, 0});
        }
        if (s.needed <= static_cast<int32_t>(heard.size())) complete();
    }
    void complete() {  // 0xf0910
        heard.clear();
        world.forget(this);
        send(static_cast<Shared&>(*shared).messages, frame.get());
        send(messages, frame.get());
        hearsFrom = static_cast<float>(static_cast<double>(world.time()) + static_cast<const Shared&>(*shared).rests);
    }
};

}  // namespace

RERUN_FUNC(jh_TriggerCounter, Shared, TriggerCounter);

}  // namespace rerun::world
