// Moves one of its pack's signals on as fast as the frame goes forwards, round and round between 0 and its most: the tread of rhCRbraintread
#include <algorithm>

#include "funcs/arena.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;                       // +34: written to this one + 1; only 0 to 3
    float most = 0, fastest = 0, scale = 0;   // +38, +3c, +40: a step moves it by the speed times `scale`
    bool unread = false;                      // +44: l1_checkStasis
    bool zeroWhenFrozen = false;              // +45; else it stays where it was
    void load(Fields& f) override {
        f("l1_packSignalId", signal), f("l1_outputMax", most), f("l1_speedMax", fastest), f("l1_speedScale", scale), f("l1_checkStasis", unread);
        f("l1_zeroOnStasis", zeroWhenFrozen);
    }
};

struct SpeedSignal : Func {
    using Func::Func;
    float last = 0;       // +14
    bool frozen = false;  // +18
    float held = 0;       // +1c: what it writes while frozen

    void step() override {  // 0x787e0
        last = frozen ? held : next();
        const int32_t signal = static_cast<const Shared&>(*shared).signal;
        if (signal >= 0 && signal <= 3) pack()->setSignal(signal + 1, last);  // any other is signal 0 in the original, which is none
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0x78860
        if (message.kind == MessageKind::Damage) {
            const int state = static_cast<const Damage&>(message).newState;
            if (state == 4) frozen = true, held = static_cast<const Shared&>(*shared).zeroWhenFrozen ? 0 : next();
            else if (state == 0) frozen = false;
        }
        Func::receive(message, delivery);
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(last), h.add(frozen), h.add(held);
    }

private:
    float next() const {  // 0x78730
        const auto& s = static_cast<const Shared&>(*shared);
        const physics::V3 ahead = axisX(frame->place().turn), &speed = frame->speed().linear;
        const double forwards = std::clamp<double>(speed.x * ahead.x + speed.y * ahead.y + speed.z * ahead.z, -s.fastest, s.fastest);
        const double most = s.most, value = forwards * s.scale + last;
        const auto around = [&] { return value - funcs::whole(value / most - 0.5) * most; };
        return static_cast<float>(value > most || value < 0 ? around() : value);
    }
};

}  // namespace
RERUN_FUNC(rh_speedSignal, Shared, SpeedSignal);
}  // namespace rerun::world
