// A frame gets as big as a signal of its pack says: at once, or on its spring
#include "funcs/pull.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct ScalerShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;                // +34: 0 to 3 for signals 1 to 4
    V3 times{1, 1, 1};                 // +38: for each axis
    float frequency = 0, damping = 0;  // +44, +48: as accelerations
    bool atOnce = false;               // +4c
    bool noZeros = false;              // +4d: an axis that would be 0 keeps its size
    bool shows = false;                // +4e: the pack, which was hidden, from the second step on
    void load(world::Fields& f) override {
        f("m1_signalId", signal), f("m1_axisCoefficients", times);
        f("m1_ks", frequency), f("m1_kd", damping);
        f("m1_instant", atOnce), f("m1_dontScaleZeros", noZeros), f("m1_makeVisible", shows);
    }
};

class Scaler final : public world::Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xf82f0
        going_ = active;
        if (active) second_ = false;
    }

    void step() override {  // 0xf83c0
        if (!going_) return;
        const auto& s = static_cast<const ScalerShared&>(*shared);
        if (s.shows && second_) pack()->hidden = false;
        else second_ = true;
        physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
        if (!body) return;
        const float signal = s.signal >= 0 && s.signal <= 3 ? pack()->signals[static_cast<size_t>(s.signal)] : 0;
        V3 size{signal * s.times.x, signal * s.times.y, signal * s.times.z};
        if (s.noZeros)
            for (int k = 0; k < 3; k++)
                if (size[k] == 0) size[k] = 1;
        spring(*body, {s.frequency, s.damping});
        if (s.atOnce) body->scale(size);
        else body->grow(size);
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(going_), h.add(second_);
    }

private:
    bool going_ = false, second_ = false;  // +14, +15
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Scaler, rerun::funcs::ScalerShared, rerun::funcs::Scaler);
}
