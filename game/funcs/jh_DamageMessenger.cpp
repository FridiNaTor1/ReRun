// The later cars' lists of switches for damage smoke and sparks, HD 0x13b5b4
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float threshold = 0;
    MessageList hurt, healed;
    void load(Fields& f) override {
        f("m1_threshold", threshold), f("m1_damageMsgs", hurt), f("m1_healMsgs", healed);
    }
};

struct Messenger final : Func {
    using Func::Func;
    bool low = false;

    void step() override {
        if (!world.setup.rules.overdrive()) return;
        auto& data = static_cast<Shared&>(*shared);
        if (low == (pack()->life <= data.threshold)) return;
        low = !low;
        send(low ? data.hurt : data.healed, frame.get());
    }
    void state(StateHash& h) const override {
        Func::state(h);
        if (world.setup.rules.overdrive()) h.add(low);
    }
};

}  // namespace
RERUN_FUNC(jh_DamageMessenger, Shared, Messenger);
}  // namespace rerun::world
