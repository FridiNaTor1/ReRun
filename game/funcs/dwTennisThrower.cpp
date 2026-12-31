// What every driver throws by hand, for the first of the two triggers (rh_Primary... of its character): two tenths of a second to reach back, then it flies
#include <cmath>

#include "funcs/figure.h"
#include "funcs/later_aim.h"
#include "funcs/pull.h"
#include "funcs/weapon.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct ThrowerShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string thrown;              // +60
    world::Ref<world::Object> sound;  // +68
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_projectile", thrown), f("m1_fireSound", sound);
    }
};

// 0x563e0: not farther from `ahead` than that
void onlyAhead(V3& way, const V3& ahead) {
    const double far = ahead.y * way.y + ahead.x * way.x + ahead.z * way.z;
    if (far > static_cast<double>(0.8944f)) return;
    const f32 z = far * ahead.z;
    way = {way.x - far * ahead.x, way.y - far * ahead.y, static_cast<double>(way.z) - z};
    physics::normalize(way);
    way = {ahead.x * 2.0 + way.x, ahead.y * 2.0 + way.y, ahead.z * 2.0 + way.z};
}

class Thrower final : public Weapon {
public:
    using Weapon::Weapon;

    double score(world::Pack* at, float wish, float reach) override {  // 0x561e0: the computer throws less often at a player
        const Planner* driver = plannerOf(*pack());
        // HD 0x9bac4, PS2 0x2a3f50. Only the computer checks its expression.
        if (world.setup.rules.overdrive() && !pack()->player && driver && (driver->expression == 2 || driver->expression == 3)) return 0;
        if (at && at->player) {
            double until = f32(next + (world.setup.rules.overdrive() ? 0.5 : 1.0));  // PS2 0x2a3f50
            if (driver) {
                if (!driver->prize) until = next - static_cast<double>(common().between) * 0.75;
                else if (driver->boss) until = next - static_cast<double>(common().between) * 0.5;
            }
            if (world.time() <= until) return 0;
        }
        return Weapon::score(at, wish, reach);
    }

    void fire() override {  // 0x56a90
        if (Figure* driver = figureOn(*pack()->rootPack())) {
            // PS2 0x2a4670, HD 0x9bca0. The pad moves as the driver reaches back.
            if (world.setup.rules.overdrive()) world.shakePad(pack(), 0.75f, 0, 1.0f / 12, 3);
            physics::Q4 turn;
            if (const world::Pack* at = target()) {
                const physics::Q4& own = frame->place().turn;
                const V3 way = towards(worldPoint(), *at, axisX(own));
                turn = physics::along(rotateBack(own, way));
            }
            driver->throwing(driver->throwingHand(), turn);
        }
        world.after(0.2f, {[](world::World&, Object* self, int) { static_cast<Thrower*>(self)->letGo(); }, this, 0});
    }

private:
    V3 towards(const V3& from, const world::Pack& at, const V3& ahead) {
        if (!world.setup.rules.overdrive()) {
            V3 way = aim(from, at, common().shotSpeed);
            onlyAhead(way, ahead);
            return way;
        }
        // HD 0x9b4c8 and 0x2aff20. A hand throw can turn by fifteen degrees.
        const V3 own = physics::speedAt(*frame->body, from);
        V3 way = shotAt(*pack()->rootPack(), from, own, at, common().shotSpeed).way;
        const double along = dot(ahead, way);
        if (along < 0.966f) {
            way = way - ahead * along;
            normalize(way);
            way += ahead * static_cast<double>(3.732f);
            normalize(way);
        }
        return way;
    }

    void letGo() {  // 0x56670
        if (packInactive) return;
        const ThrowerShared& s = static_cast<const ThrowerShared&>(*shared);
        const double fast = s.shotSpeed;
        physics::Pose place = worldPlace();
        if (const Figure* driver = figureOn(*pack()->rootPack()))
            if (const physics::Frame* hand = driver->hand(driver->throwingHand())) place.position = hand->pose.position;
        const world::Pack* at = target();
        if (const auto* sound = dynamic_cast<const world::Resource*>(s.sound.get())) world.hear(*this, {&sound->data, place.position, {}});
        if (at) {
            const V3 way = towards(place.position, *at, axisX(place.turn));
            place.turn = physics::along(way);
        } else {
            turnAbout(place.turn, 1, 0.015625);
        }
        const V3 x = axisX(place.turn), y = axisY(place.turn);
        physics::Motion speed = worldSpeed();
        V3 &line = speed.linear, &turning = speed.angular;
        line = {x.x * fast + line.x, x.y * fast + line.y, x.z * fast + line.z};
        const bool later = world.setup.rules.overdrive();
        const double spin = later ? 8 : 12;  // HD 0x9b5ac, PS2 0x2a4090
        turning = {y.x * spin + turning.x, y.y * spin + turning.y, y.z * spin + turning.z};
        if (!later) {
            const double step = world.stepLength();
            V3& p = place.position;
            p = {line.x * step + p.x, line.y * step + p.y, line.z * step + p.z};
        }
        const world::Ref<world::Pack> made = throwBatch(world, s.thrown, place, speed, !later);
        if (!made) return;
        made->sendSpawned(frame.get(), this);
        if (later) made->activateNow();  // PS2 0x2a4090, HD 0x9b640. Move from the hand this step.
        world.space->ignore(*pack()->rootPack()->body, *made->body, 0.25);
        if (later) {  // HD 0x9b72c
            // The new projectile has the later resting spring (HD 0x2666cc,
            // PS2 0x19da90). The additional pull starts next step.
            auto& body = world.space->softBodies().force(*made->root().body);
            body.setSpring(6, 0.375);
            growRound(world, body, 4, false);
        }
    }
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwTennisThrower, rerun::funcs::ThrowerShared, rerun::funcs::Thrower);
}
