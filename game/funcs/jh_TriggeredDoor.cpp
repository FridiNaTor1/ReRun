// A door that a command opens and that closes by itself or by the next command: the signal of a joint goes from one value to the other.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;                                 // +34
    float openValue = 0, closedValue = 0;               // +38, +3c
    float closedTime = 0, openingTime = 0;              // +40, +44: below 0 it stays so until a command comes
    float openTime = 0, closingTime = 0;                // +48, +4c
    bool opensWhileClosing = false, closesWhileOpening = false;  // +50, +51
    MessageList opening, open, closing, closed;         // +54, +5c, +64, +6c: when that begins
    void load(Fields& f) override {
        f("m1_signalId", signal), f("m1_openValue", openValue), f("m1_closedValue", closedValue);
        f("m1_closedTime", closedTime), f("m1_openingTime", openingTime), f("m1_openTime", openTime), f("m1_closingTime", closingTime);
        f("m1_canOpenWhileClosing", opensWhileClosing), f("m1_canCloseWhileOpening", closesWhileOpening);
        f("m1_startOpeningMsgs", opening), f("m1_startOpenMsgs", open), f("m1_startClosingMsgs", closing), f("m1_startClosedMsgs", closed);
    }
};

class TriggeredDoor final : public Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xeff20, 0xefb90
        ready_ = active;
        if (active) stay(State::Closed);
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0xefe40
        if (message.kind == MessageKind::Command) {
            if (!ready_) return;
            if (static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) {
                if (state_ == State::Closed ? time_ < 0 : state_ == State::Closing && data().opensWhileClosing) open();
                else if (state_ == State::Open ? time_ < 0 : state_ == State::Opening && data().closesWhileOpening) close();
            }
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xeff30
        if (!ready_ || time_ < 0) return;
        const float gone = static_cast<float>(static_cast<double>(world.time()) - since_);
        const State now = state_;
        if (now == State::Opening || now == State::Closing) {
            const float part = time_ > 0 ? static_cast<float>(static_cast<double>(gone) / time_) : 1.0f;
            pack()->setSignal(data().signal >= 0 && data().signal <= 3 ? data().signal + 1 : 0, static_cast<float>(between(from_, to_, part)));
        }
        if (!(time_ <= gone)) return;
        switch (now) {
            case State::Closed: return open();
            case State::Opening: return stay(State::Open);
            case State::Open: return close();
            case State::Closing: return stay(State::Closed);
        }
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(static_cast<uint32_t>(state_)), h.add(from_), h.add(to_), h.add(since_), h.add(time_);
    }

private:
    enum class State : uint32_t { Closed = 1, Opening, Open, Closing };

    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void say(MessageList& list) { world.send(list, this, frame.get()); }
    static double between(float from, float to, float part) {
        const float x = part < 1 ? (part <= 0 ? 0 : part) : 1;
        return (static_cast<double>(to) - from) * x + from;
    }

    void stay(State state) {  // 0xefce0, 0xefe00
        auto& s = static_cast<Shared&>(*shared);
        const bool opened = state == State::Open;
        since_ = world.time();
        time_ = opened ? s.openTime : s.closedTime;
        from_ = to_ = opened ? s.openValue : s.closedValue;
        state_ = state;
        say(opened ? s.open : s.closed);
    }
    // From where it stands, in the part of the time that is left
    void turnTo(State state, float here, float there, float seconds) {
        if (state_ == State::Opening || state_ == State::Closing) {
            const double at = between(from_, here, static_cast<float>((static_cast<double>(world.time()) - since_) / time_));
            from_ = static_cast<float>(at);
            time_ = static_cast<float>((1.0 - (at - here) / (static_cast<double>(there) - here)) * seconds);
        } else {
            time_ = seconds;
            from_ = here;
        }
        since_ = world.time();
        to_ = there;
        state_ = state;
    }
    void open() {  // 0xefc00
        auto& s = static_cast<Shared&>(*shared);
        turnTo(State::Opening, s.closedValue, s.openValue, s.openingTime);
        say(s.opening);
    }
    void close() {  // 0xefd20
        auto& s = static_cast<Shared&>(*shared);
        turnTo(State::Closing, s.openValue, s.closedValue, s.closingTime);
        say(s.closing);
    }

    bool ready_ = false;           // +14
    State state_ = State::Closed;  // +18
    float from_ = 0, to_ = 0;      // +1c, +20
    float since_ = 0, time_ = 0;   // +24, +28
};

}  // namespace

RERUN_FUNC(jh_TriggeredDoor, Shared, TriggeredDoor);

}  // namespace rerun::world
