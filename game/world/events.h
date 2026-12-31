#pragma once
// Events (Xbox 0x2bfd00, HD 0x290628) have one list of listeners per number. Unlike messages they have no target.
// rtf_event_handler is the base of all listeners: smoosh_handler, cf_DamageFx and others say what they do with an event.
#include "world/message.h"
#include "world/pack.h"

namespace rerun::world {

struct GameEvent {
    uint32_t what = 0;
    Pack* pack = nullptr;       // who did it
    Frame* frame = nullptr;     // where it happened: of the pack that it was done to, or null
    Delivery delivery{};        // where, and how fast
    uint32_t value = 0;
};

class SharedEventHandler : public SharedFunc {
public:
    using SharedFunc::SharedFunc;
    uint8_t first = 0, last = 0;  // +34, +35: listens for all from the first to the last
    MessageList messages;         // +38
    void load(Fields&) override;
};

class EventHandler : public Func {
public:
    using Func::Func;
    void runs(bool on) override;                // 0x19e470
    virtual void listen();                      // vtable +24, 0x19e660
    virtual void event(const GameEvent& event);  // vtable +20, 0x19df80: sends its messages as from the event

protected:
    void listenFor(uint32_t event);             // 0x19e5d0
};

}  // namespace rerun::world
