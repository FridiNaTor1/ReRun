// Hangs something on what drives through it: the gliders of the space ramp. Not twice within its time, and not a second one of the same kind.
// The later versions' ramps give a Seeking Missile with it
#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/marks.h"
#include "funcs/moves.h"
#include "funcs/shelf.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string batch;                            // +34
    int32_t sensor = 0;                           // +3c
    float notAgain = 1;                           // +40: seconds
    bool passes = true, onlyCars = true;          // +44, +45
    bool once = true, straight = true;            // +46, +47
    float mostTurned = 30, mostBeside = 30;       // +48, +4c: degrees
    void load(Fields& f) override {
        f("m1_pickupPid", batch), f("m1_sensorId", sensor), f("m1_disableTime", notAgain), f("m1_cancelCollisions", passes), f("m1_carsOnly", onlyCars);
        f("m1_noMulti", once), f("m1_applyConstraints", straight), f("m1_facingAngle", mostTurned), f("m1_offsetAngle", mostBeside);
    }
};

double degreesBetween(const V3& a, const V3& b) {
    const double cosine = std::clamp(f32(a.z * b.z + a.y * b.y + a.x * b.x).value(), -1.0f, 1.0f);
    return physics::arcTangent(std::sqrt((1.0 - cosine) * (1.0 + cosine)), cosine) * static_cast<double>(57.29578f);  // 0x27e738
}

class Pickup final : public Func {
public:
    using Func::Func;

    physics::Answer contact(const physics::Contact& c) override {  // 0xfbcb0
        const Shared& s = static_cast<const Shared&>(*shared);
        if (!funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        const physics::Answer answer = s.passes ? physics::Answer::Ignore : physics::Answer::Go;
        const Ref<Pack> who = c.other->pack->owner->rootPack();
        if (s.onlyCars && who->kind() != 6) return answer;
        const physics::Pose& its = who->root().place();
        const bool later = world.setup.rules.overdrive();
        const V3 own = axisX(worldPlace().turn);
        if (s.straight && later) {  // PS2 0x2c4a50, HD 0x10c598: only not from the side or from behind
            if (dot(own, axisX(its.turn)) < 0.25) return answer;
        } else if (s.straight) {
            const f32 turned = degreesBetween(own, axisX(its.turn));
            const V3 at = worldPoint();
            V3 way{static_cast<double>(at.x) - its.position.x, static_cast<double>(at.y) - its.position.y, static_cast<double>(at.z) - its.position.z};
            normalize(way);
            if (std::abs(static_cast<double>(turned)) > s.mostTurned || degreesBetween(way, own) > s.mostBeside) return answer;
        }
        std::erase_if(had_, [&](const Had& h) { return static_cast<double>(world.time()) - h.when >= h.time; });  // 0xbf240
        if (std::any_of(had_.begin(), had_.end(), [&](const Had& h) { return h.who == who.get(); })) return answer;
        had_.push_back({who.get(), world.time(), s.notAgain});
        if (const Ref<Pack> made = funcs::throwBatch(world, s.batch, its, who->root().speed())) {
            if (s.once && std::any_of(who->children.begin(), who->children.end(), [&](const Ref<Pack>& p) { return p->shared->name() == made->shared->name(); })) {
                made->deactivate();
                return answer;
            }
            made->attachLater(who->root(), {});  // 0x2b492c
            if (later) arm(*who);
        }
        Func::contact(c);
        return answer;
    }

    void drop() override { had_.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        for (const Had& had : had_) h.add(had.who), h.add(had.when);
    }

private:
    static constexpr uint8_t kMissile = 26;  // HD 0x10cc10

    // PS2 0x20e7b0, as from a shelf (rh_unlockedWeaponSpawn)
    void arm(Pack& car) {
        if (car.kind() != 6) return;
        if (const auto* flat = car.notes.find<IsFlattened>(); flat && flat->on) return;
        uint32_t& cues = car.notes.get<DriverCues>().bits;
        cues = (cues & ~DriverCues::kPleased) | 1u << DriverCues::kPleasedShift | DriverCues::kTook;
        funcs::equip(car, kMissile);
        world.shakePad(&car, 0.5f, 0.25f, 0.25f, 4);
    }

    struct Had {
        Weak<Pack> who;
        float when, time;
    };
    std::vector<Had> had_;  // +14
};

}  // namespace

RERUN_FUNC(jh_Pickup, Shared, Pickup);

}  // namespace rerun::world
