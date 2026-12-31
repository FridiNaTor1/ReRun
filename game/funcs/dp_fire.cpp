// Throws up fire: in each step so many times two of the same thing at a place by chance in a box around its own. No pack of the disc has it
#include "physics/space.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string first, second;  // +34, +3c: the second one is never read
    void load(Fields& f) override { f("m1_FireParticle0", first), f("m1_FireParticle1", second); }
};

class Fire final : public Func {
public:
    using Func::Func;
    void load(Fields& f) override { f("m0_NumberFire", times_), f("m0_FireSpread", spread_); }

    void step() override {  // 0x8f350
        constexpr float kAny = 6.103702e-05f;  // 0x27ae88: a random number times this is 0 to 2
        const auto& s = static_cast<const Shared&>(*shared);
        const physics::Pose own = frame->place();
        for (int i = 0; i < times_; i++) {
            const Ref<Pack> one = world.makeBatch(s.first), two = world.makeBatch(s.first);
            if (!one || !two) continue;
            physics::Pose place = own;
            const V3 axes[] = {axisX(own.turn), axisY(own.turn), axisZ(own.turn)};
            for (size_t k = 0; k < 3; k++) {
                const f32 far = static_cast<double>(world.random.next()) * kAny - 1.0;
                const double wide = spread_[static_cast<int>(k)];
                const f32 x = far * axes[k].x * wide, z = far * axes[k].z;
                place.position = {x + place.position.x, far * axes[k].y * wide + place.position.y, z * wide + place.position.z};
            }
            const physics::Motion speed{frame->speed().linear, {}};
            for (Pack* pack : {one.get(), two.get()}) {
                pack->setPlace(place);
                pack->setSpeed(speed);
                pack->activate();
            }
        }
    }

private:
    int times_ = 2;  // +14
    V3 spread_;      // +18
};

}  // namespace

RERUN_FUNC(dp_fire, Shared, Fire);

}  // namespace rerun::world
