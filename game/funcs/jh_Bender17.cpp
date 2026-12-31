// Bends a frame as far as a signal of its pack says: a launcher's arm that is wound up, the propeller's end, a weight. When it is switched off the
// frame springs back
#include <algorithm>
#include <array>

#include "funcs/pull.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct BenderShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;               // +34: 0 to 3
    int32_t axis = 0;                 // +38: along which the curve goes: 0 x, 1 y, 2 z
    float way = 0, speed = 0;         // +3c: the spring that brings it back
    std::array<physics::V3, 7> to;    // +44: how far its points go when the signal is 1
    bool root = false;                // +98: bends the root of what its pack hangs on
    void load(world::Fields& f) override {
        f("m1_bendSignalId", signal), f("m1_axis", axis), f("m1_reboundKs", way), f("m1_reboundKd", speed), f("m1_rootPackRootFrame", root);
        static constexpr std::array names{"m1_ffdQ00", "m1_ffdQ01", "m1_ffdQ02", "m1_ffdQ03", "m1_ffdQ04", "m1_ffdQ05", "m1_ffdQ06"};
        for (size_t i = 0; i < names.size(); i++) f(names[i], to[i]);
    }
};

class Bender final : public world::Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0x10a7b0
        if (active) bends_ = false;
    }
    void runs(bool on) override {
        if (on) bends_ = true;
        else if (bends_) letGo();
    }

    void step() override {  // 0x10a8b0
        if (!bends_) return;
        const Shared& s = data();
        physics::SoftBody* body = world.space->softBodies().bend(*(s.root ? pack()->rootPack()->root() : *frame).body);
        if (!body) return;
        spring(*body, {100, 10});
        const double by = s.signal >= 0 && s.signal <= 3 ? std::clamp(pack()->signals[static_cast<size_t>(s.signal)], 0.0f, 1.0f) : 0.0;
        physics::SoftPoints push{{static_cast<uint8_t>(s.axis == 1 || s.axis == 2 ? s.axis : 0), physics::SoftForm::Curved}, {}};
        for (const physics::V3& to : s.to) push.at.push_back(to * by);
        body->push(push, physics::f32(body->spring.way / (world.space->softBodies().time.rate - body->spring.speed)));
    }

    void state(world::StateHash& h) const override { Func::state(h), h.add(bends_); }

private:
    using Shared = BenderShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void letGo() {  // 0x10a760
        bends_ = false;
        if (physics::SoftBody* body = world.space->softBodies().bend(*frame->body)) spring(*body, {data().way, data().speed});
    }

    bool bends_ = false;  // +14
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Bender17, rerun::funcs::BenderShared, rerun::funcs::Bender);
}
