// The edges of an arena (0x10a4c0): only cars bounce off them, and bombs that fall apart there little by little; all else goes through; a harpoon
// with its catch ends there.
#include "funcs/arena.h"
#include "funcs/harpoon.h"
#include "funcs/moves.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = 0;     // +34
    bool onlyFlying = false;  // +38: only cars that something has thrown
    void load(Fields& f) override { f("m1_sensorId", sensor), f("m1_onlyBounceCanFly", onlyFlying); }
};

struct BouncebackSensor final : Func {
    using Func::Func;

    physics::Answer contact(const physics::Contact& c) override {
        const auto& s = static_cast<const Shared&>(*shared);
        if (!funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        Pack& other = *c.other->pack->owner->rootPack();
        if (world.setup.rules.overdrive()) return later(c, other, s.onlyFlying);
        if (other.kind() == 8) {
            if ((world.ticks() & 0x7f) == 0) other.hurt(other.root(), 0.125f, nullptr, nullptr, other.root().place().position, {0, 0, -1});
            return physics::Answer::Go;
        }
        if (other.kind() == 6) {
            const CanFly* flies = other.notes.find<CanFly>();
            if (!s.onlyFlying || (flies && flies->on)) return Func::contact(c);
        }
        if (other.kind() == 9 && !other.body->root().children.empty())  // with a catch
            if (auto* harpoon = dynamic_cast<funcs::Harpoon*>(other.find("dp_harpoon", false))) harpoon->endNow();
        return physics::Answer::Ignore;
    }

    // PS2 0x2b2800, HD 0xe0cd0: a sheep ends at the fence, a catching harpoon is let go there, and a hard hit makes a blue star
    physics::Answer later(const physics::Contact& c, Pack& other, bool onlyFlying) {
        const auto star = [&] {
            if (c.speed > 8.0) world.bursts.star(world, deliveryOf(c).place, 4, 0xff0000);
        };
        if (other.kind() == 8) {
            star();
            other.setDamage(5);
            return physics::Answer::Stop;
        }
        if (!other.driven) {
            auto* harpoon = other.kind() == 9 ? dynamic_cast<funcs::Harpoon*>(other.find("dp_harpoon", false)) : nullptr;
            if (!harpoon) return physics::Answer::Ignore;
            harpoon->endNow();
            return physics::Answer::Stop;
        }
        if (onlyFlying) {
            const CanFly* flies = other.notes.find<CanFly>();
            if (!flies || !flies->on) return physics::Answer::Ignore;
        }
        star();
        return physics::Answer::Go;
    }
};

}  // namespace

RERUN_FUNC(jh_BouncebackSensor, Shared, BouncebackSensor);

}  // namespace rerun::world
