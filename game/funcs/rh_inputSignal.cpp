// Writes into one of its pack's signals what the driver does: gas, steering or pitch. For the moving parts of rhKungPow
#include "funcs/match_parts.h"
#include "funcs/wishes.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;                             // +34: written to this one + 1; only 0 to 3
    float most = 0, scale = 0;                      // +38, +3c
    bool turn = false, pitch = false, thrust = false;  // +40, +41, +42
    bool unread = false;                            // +43: l1_checkStasis
    bool zeroWhenFrozen = false;                    // +44; else it stays as it was
    void load(Fields& f) override {
        f("l1_packSignalId", signal), f("l1_outputMax", most), f("l1_scale", scale), f("l1_useTurn", turn), f("l1_usePitch", pitch);
        f("l1_useThrust", thrust), f("l1_checkStasis", unread), f("l1_zeroOnStasis", zeroWhenFrozen);
    }
};

struct InputSignal : Func {
    using Func::Func;
    float frozen = 0;  // +14: what it writes while its pack is frozen

    void step() override {  // 0x7c160
        const int32_t signal = data().signal;
        if (signal < 0 || signal > 3) return;  // the original asks for signal 0 of the pack, which is none
        pack()->setSignal(signal + 1, pack()->damage == 4 ? frozen : now());
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0x7c290
        if (message.kind == MessageKind::Damage && static_cast<const Damage&>(message).newState == 4) frozen = data().zeroWhenFrozen ? 0 : now();
        Func::receive(message, delivery);
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(frozen);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    float now() const {  // 0x7c0e0
        const Shared& s = data();
        const funcs::Wishes wishes = funcs::wishesOf(*pack());
        const double wish = s.pitch ? wishes.pitch : s.thrust ? static_cast<double>(wishes.thrust) - wishes.reverse : s.turn ? wishes.turn : 0.0;
        const auto out = static_cast<float>(wish * s.scale);
        return out > s.most ? s.most : out < -s.most ? -s.most : out;
    }
};

}  // namespace
RERUN_FUNC(rh_inputSignal, Shared, InputSignal);
}  // namespace rerun::world
