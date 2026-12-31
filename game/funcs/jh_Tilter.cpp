// Something that tilts forward, stays, tilts back and stays, again and again: it writes the angle to a signal of its pack, which a hinge follows.
// Command 0 sends it back when it stays for good (0xf1bc0, 0xf1c70).
#include <numbers>

#include "physics/number.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Way {
    float angle = 0, time = 0, stay = 0;  // degrees, seconds
    bool sticks = false;                  // stays until the command
    MessageList arrives, leaves;
};

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;      // +34
    Way forward, backward;   // +38 to +74
    bool sinusoidal = false; // +52
    void load(Fields& f) override {
        f("m1_tiltSignalId", signal);
        f("m1_forwardAngle", forward.angle), f("m1_backwardAngle", backward.angle);
        f("m1_tiltForwardTime", forward.time), f("m1_tiltBackwardTime", backward.time);
        f("m1_stayForwardTime", forward.stay), f("m1_stayBackwardTime", backward.stay);
        f("m1_stickForward", forward.sticks), f("m1_stickBackward", backward.sticks);
        f("m1_sinusoidalTilt", sinusoidal);
        f("m1_forwardMsgs", forward.arrives), f("m1_tiltingForwardMsgs", forward.leaves);
        f("m1_backwardMsgs", backward.arrives), f("m1_tiltingBackwardMsgs", backward.leaves);
    }
};

struct Tilter final : Func {
    using Func::Func;
    struct Lists {
        MessageList arrives, leaves;
    } forward_, backward_;  // +14 to +30: empty on the disc
    enum class State : uint32_t { None, Forward, Backward, ToForward, ToBackward } state_ = State::None;  // +34
    bool on_ = false;               // +38
    float angle_ = 0;               // +3c
    float from_ = 0, to_ = 0;       // +40, +44
    float since_ = 0, time_ = 0;    // +48, +4c

    void load(Fields& f) override {
        f("m0_forwardMsgs", forward_.arrives), f("m0_tiltingForwardMsgs", forward_.leaves);
        f("m0_backwardMsgs", backward_.arrives), f("m0_tiltingBackwardMsgs", backward_.leaves);
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(static_cast<uint32_t>(state_)), h.add(on_), h.add(angle_), h.add(from_), h.add(to_), h.add(since_), h.add(time_);
    }

    void runs(bool on) override {
        if (!on) on_ = false;
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            world.after(0, {[](World&, Object* self, int) { static_cast<Tilter*>(self)->begin(); }, this, 0});
        } else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) {
            if (state_ == State::Forward && data().forward.sticks) tilt(false);
            else if (state_ == State::Backward && data().backward.sticks) tilt(true);
        }
        Func::receive(message, delivery);
    }

    void step() override {
        if (!on_) return;
        const bool stays = state_ == State::Forward || state_ == State::Backward;
        if (stays) {
            if ((state_ == State::Forward ? data().forward : data().backward).sticks || !over()) return;
            tilt(state_ == State::Backward);
        } else {
            turn();
            if (over()) stay(state_ == State::ToForward);
        }
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }
    bool over() const { return static_cast<double>(time_) + since_ < world.time(); }
    void say(MessageList& first, MessageList& second) { send(first, frame.get()), send(second, frame.get()); }

    void begin() {  // 0xf1ba0
        if (packInactive) return;
        on_ = true;
        angle_ = 0;
        tilt(true);
    }
    void tilt(bool forward) {  // 0xf19c0, 0xf1ab0
        Way& way = forward ? data().forward : data().backward;
        from_ = angle_;
        to_ = static_cast<float>(way.angle * static_cast<double>(0.017453292f));
        time_ = way.time;
        since_ = world.time();
        state_ = forward ? State::ToForward : State::ToBackward;
        say(way.leaves, (forward ? forward_ : backward_).leaves);
    }
    void stay(bool forward) {  // 0xf17e0, 0xf18d0
        Way& way = forward ? data().forward : data().backward;
        from_ = to_ = angle_;
        time_ = way.stay;
        since_ = world.time();
        state_ = forward ? State::Forward : State::Backward;
        say(way.arrives, (forward ? forward_ : backward_).arrives);
    }
    void turn() {  // 0xf16d0
        double part = (static_cast<double>(world.time()) - since_) / time_;
        if (data().sinusoidal) part *= physics::sine(part * static_cast<double>(std::numbers::pi_v<float> / 2));
        angle_ = static_cast<float>((static_cast<double>(to_) - from_) * part + from_);
        const int32_t signal = data().signal;
        pack()->setSignal(signal >= 0 && signal <= 3 ? signal + 1 : 0, angle_);
    }
};

}  // namespace

RERUN_FUNC(jh_Tilter, Shared, Tilter);

}  // namespace rerun::world
