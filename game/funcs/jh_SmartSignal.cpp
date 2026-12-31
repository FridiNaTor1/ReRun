// Writes a signal of its pack over a given time: held, straight, along a sine, a square or in stairs; once, there and back, or again and again.
#include <algorithm>
#include <cmath>
#include <span>

#include "data/signal_changes.h"
#include "physics/number.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_castle.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;     // +34: 0 to 3 for signals 1 to 4
    // The first of these that is set, +38 to +3c
    bool flat = false, linear = false, sine = false, square = false, stairs = false;
    float from = 0, to = 0;  // +40, +44
    float stair = 0;         // +48
    float seconds = 0;       // +4c
    float latest = 0;        // +50: begins up to so much later by itself
    bool endsItself = false, loops = false, thereAndBack = false, byItself = false;  // +54 to +57
    MessageList begins, ends, again;  // +58, +60, +68
    void load(Fields& f) override {
        f("m1_signalId", signal);
        f("m1_flat", flat);
        f("m1_linear", linear);
        f("m1_sinusoidal", sine);
        f("m1_parabolic", square);
        f("m1_stairStep", stairs);
        f("m1_start", from);
        f("m1_stop", to);
        f("m1_step", stair);
        f("m1_time", seconds);
        f("m1_offset", latest);
        f("m1_autoStop", endsItself);
        f("m1_loop", loops);
        f("m1_reverse", thereAndBack);
        f("m1_startImmediately", byItself);
        f("m1_startMsgs", begins);
        f("m1_stopMsgs", ends);
        f("m1_loopMsgs", again);
    }
};

struct SmartSignal : Func {
    using Func::Func;
    MessageList begins, ends, again;  // +14, +1c, +24
    bool going = false;     // +2c
    float began = 0;        // +30
    bool held = false;      // +38: it was going when it was switched off
    float heldAt = 0;       // +3c
    float range = 0;        // +40
    float stairsInOne = 0;  // +44
    void load(Fields& f) override {
        f("m0_startMsgs", begins);
        f("m0_stopMsgs", ends);
        f("m0_loopMsgs", again);
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(going);
        h.add(began);
        h.add(held);
        h.add(heldAt);
        h.add(range);
        h.add(stairsInOne);
    }
    Shared& data() const { return static_cast<Shared&>(*shared); }

    // 0xf5820
    void runs(bool on) override {
        if (!on && going) {
            heldAt = world.time();
            held = true;
            going = false;
        } else if (held) {
            held = false;
            going = true;
            began = static_cast<float>(static_cast<double>(world.time()) - heldAt + began);
        }
    }

    bool matches(std::span<const SignalChange> changes) const {
        const auto& source = *pack()->shared;
        return std::ranges::any_of(changes, [&](const SignalChange& change) {
            return change.functions == source.funcs.size() && change.pack == source.name() &&
                   source.funcs[change.index] == shared && change.signal == data().signal;
        });
    }

    // 0xf5c10. Command 0 begins it anew, 1 ends it; the switch only holds it
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            const Shared& s = data();
            going = false;
            const double whole = static_cast<double>(s.to) - s.from;
            range = static_cast<float>(whole);
            if (s.stairs) {
                stairsInOne = static_cast<float>(1.0 / s.stair);
                range = static_cast<float>(whole - whole / s.seconds * world.stepLength());
            }
            const auto layout = pack()->shared->data.layout;
            const bool later = world.setup.rules.overdrive();
            if (later && layout == pita::Layout::Overdrive && matches(kMissingStartsBefore)) world.random.next();
            if (s.byItself) {
                begin(0);
                // Keep the installed animation. Only starts present in HD
                // advance the simulation stream, even with zero offset.
                const bool local = later && layout == pita::Layout::Xbox && matches(kXboxOnlyStarts);
                const auto roll = local ? Random(world.random).next() : world.random.next();
                began = static_cast<float>(static_cast<double>(roll) * s.latest * 3.051851e-05f + world.time());
            }
        } else if (message.kind == MessageKind::Command && acts()) {
            const auto command = static_cast<uint8_t>(static_cast<const Command&>(message).command);
            if (command == 0) begin(0);
            else if (command == 1) end();
        }
        Func::receive(message, delivery);
    }

    // 0xf5870
    void begin(float gone) {
        began = static_cast<float>(static_cast<double>(world.time()) - gone);
        going = true;
        held = false;
        send(begins, frame.get());
        send(data().begins, frame.get());
    }
    // 0xf5950
    void end() {
        going = false;
        held = false;
        const bool loops = data().loops;
        send(loops ? again : ends, frame.get());
        send(loops ? data().again : data().ends, frame.get());
    }

    // 0xf5a50
    void step() override {
        if (!going) return;
        const Shared& s = data();
        float part = static_cast<float>((static_cast<double>(world.time()) - began) / s.seconds);
        const bool back = s.thereAndBack && part >= 1;
        if (back) part = static_cast<float>(2.0 - part);
        const double x = part >= 1 ? 1.0 : part <= 0 ? 0.0 : static_cast<double>(part);
        float value = 0;
        if (s.flat) value = s.from;
        else if (s.linear) value = static_cast<float>(x * range + s.from);
        else if (s.sine) value = static_cast<float>(physics::sine(x * static_cast<double>(1.5707964f)) * range + s.from);
        else if (s.square) value = static_cast<float>(x * range * x + s.from);
        else if (s.stairs) value = static_cast<float>(std::floor(static_cast<float>((x * range + s.from) * stairsInOne)) * s.stair);
        pack()->setSignal(s.signal >= 0 && s.signal <= 3 ? s.signal + 1 : 0, value);
        if (back ? !(part <= 0) : !(part >= 1)) return;
        if (s.loops) begin(static_cast<float>((static_cast<double>(part) - 1.0) * s.seconds));
        else if (s.endsItself) end();
    }
};

}  // namespace

void wheelSpin(Pack& pack) {
    Ref<Shared> data = new Shared(pack.world);
    data->made = findFuncClass("jh_SmartSignal");
    data->name = "ss [ring spin]";
    data->stepList = 1;
    data->signal = 1;
    data->flat = data->loops = data->byItself = true;
    data->from = data->to = data->seconds = 1;
    Ref<SmartSignal> spin = new SmartSignal(pack.world);
    spin->shared = data;
    spin->frame = &pack.root();
    pack.funcs.push_back(spin);
}

RERUN_FUNC(jh_SmartSignal, Shared, SmartSignal);

}  // namespace rerun::world
