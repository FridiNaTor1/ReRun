// Something short-lived that swells and shrinks with its age: puffs, the ball of light and the ring of an explosion. Six sizes over its life, with a
// smooth line between them
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    V3 first, second;      // +34, +40: three sizes for each half of its life
    V3 factors{1, 1, 1};   // +4c: how much of it each axis takes
    void load(Fields& f) override { f("env0", first), f("env1", second), f("xyzScaleFactors", factors); }
};

class EnvelopeScaler final : public Func {
public:
    using Func::Func;

    void drawn() override {  // 0x5ffd0
        const Shared& s = static_cast<const Shared&>(*shared);
        const V3 &a = s.first, &b = s.second;
        double age = 1.0 - pack()->life;
        const auto part = [&](double from) { age = (age - from) * 4.0; };
        // Between the middles of neighbours, by way of the size in between
        const auto curve = [&](double from, double by, double to) {
            const double left = 1.0 - age, once = left * age;
            return to * age * age + from * left * left + (once + once) * by;
        };
        double size;
        if (age <= 0.25) {
            part(0);
            const double left = 1.0 - age, once = left * age;
            size = (a.y + a.z) * 0.5 * age * age + (once + once) * a.y + left * a.x * left;
        } else if (age <= 0.5) {
            part(0.25);
            size = curve((a.y + a.z) * 0.5, a.z, (a.z + b.x) * 0.5);
        } else if (age <= 0.75) {
            part(0.5);
            size = curve((a.z + b.x) * 0.5, b.x, (b.x + b.y) * 0.5);
        } else {
            part(0.75);
            const double left = 1.0 - age, once = left * age;
            size = (b.x + b.y) * 0.5 * left * left + (once + once) * b.y + age * b.z * age;
        }
        size -= 1.0;
        const V3 times{size * s.factors.x + 1.0, size * s.factors.y + 1.0, size * s.factors.z + 1.0};
        physics::SoftBody& body = world.space->softBodies().force(*frame->body);
        body.keeps = true;
        physics::SoftPoints points = body.rest({});
        for (V3& p : points.at) p = {times.x * p.x, times.y * p.y, times.z * p.z};
        body.setPoints(points);
    }
};

}  // namespace

RERUN_FUNC(dwEnvelopeScaler, Shared, EnvelopeScaler);

}  // namespace rerun::world
