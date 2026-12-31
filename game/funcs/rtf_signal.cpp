// Writes one of its pack's signals in every step: a wave over another signal, mostly over the time.
#include <bit>
#include <cmath>

#include "physics/number.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_castle.h"
#include "world/world.h"

namespace rerun::world {
namespace {

enum class Wave : uint8_t { Square, Saw, Sine, Triangle };

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    uint8_t signal = 0;           // +34: written to this one + 1
    Wave wave = Wave::Square;     // +35
    Scalar input, strength;       // +38, +3c
    float from = 0, to = 0;       // +40, +44: the wave's ends
    float rate = 1, phase = 0;    // +48, +4c: turns for each unit of the input, turns at its zero
    void load(Fields& f) override {
        signal = f.byte(0x34);
        wave = static_cast<Wave>(f.byte(0x35));
        input.bits = f.word(0x38);
        strength.bits = f.word(0x3c);
        from = f.number(0x40);
        to = f.number(0x44);
        rate = f.number(0x48);
        phase = f.number(0x4c);
    }
};

struct Signal : Func {
    using Func::Func;

    // 0x1d5420
    void step() override {
        const auto& s = static_cast<const Shared&>(*shared);
        const float turns = static_cast<float>(static_cast<double>(world.number(s.input, pack())) * s.rate + s.phase);
        const double strength = world.number(s.strength, pack());
        // The part of the turn, in steps of 1/65535
        const uint32_t part = static_cast<uint32_t>(physics::toNearest(static_cast<double>(turns) * 65535.0)) & 0xffff;
        double x = static_cast<double>(part) * static_cast<double>(std::bit_cast<float>(0x37800080u));
        // PS2 0x1d94b0 takes the part itself. The Xbox is late by a 65536th of a turn for each turn so far.
        if (world.setup.rules.overdrive()) x = turns - static_cast<float>(static_cast<int32_t>(turns < 0 ? turns - 1.0f : turns));
        const double from = s.from, to = s.to;
        double value = 0;
        switch (s.wave) {
            case Wave::Square: value = (x < 0.5 ? from : to) * strength; break;
            case Wave::Saw: value = ((to - from) * x + from) * strength; break;
            case Wave::Sine: value = ((to - from) * physics::sine(x * static_cast<double>(6.2831855f)) + (to + from)) * strength * 0.5; break;
            case Wave::Triangle: value = (std::fabs(x + x - 1.0) * (from - to) + to) * strength; break;
        }
        world.setSignal(s.signal + 1, static_cast<float>(value), pack());
    }
};

}  // namespace

// The two square waves in the original castle have equal ends.
Ref<Func> gateSignal(Pack& gate, bool raise) {
    Ref<Shared> data = new Shared(gate.world);
    data->made = findFuncClass("rtf_signal");
    data->name = raise ? "raise signal" : "drop signal";
    data->frame = 1;
    data->stepList = 1;
    data->input.bits = 0xffffff0c;
    data->strength.bits = std::bit_cast<uint32_t>(1.f);
    data->from = data->to = raise ? 0 : -6;
    Ref<Signal> signal = new Signal(gate.world);
    signal->shared = data;
    signal->frame = gate.frames.at(1).get();
    signal->switchedOff = raise;
    gate.funcs.push_back(signal);
    return signal;
}

void wheelClock(Pack& pack) {
    Ref<Shared> data = new Shared(pack.world);
    data->made = findFuncClass("rtf_signal");
    data->name = "Signal";
    data->stepList = 1;
    data->wave = Wave::Saw;
    data->input.bits = 0xffffff0c;
    data->strength.bits = std::bit_cast<uint32_t>(1.f);
    data->to = 4;
    data->rate = 0.25f;
    Ref<Signal> clock = new Signal(pack.world);
    clock->shared = data;
    clock->frame = &pack.root();
    pack.funcs.insert(pack.funcs.begin() + 1, clock);
}

RERUN_FUNC(rtf_signal, Shared, Signal);

}  // namespace rerun::world
