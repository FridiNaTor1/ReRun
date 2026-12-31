// Ends every car that touches it: sets it on fire, lets it fall to pieces, or just takes it away (the flame jets in space)
#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/cinder.h"
#include "funcs/kill_commentary.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    bool onlyOne = false;  // +34: only where the shape is the sensor of that number
    int32_t sensor = 0;    // +38
    int32_t death = 0;     // +3c: 2 burns, 3 falls to pieces, all others end at once
    Ref<Object> sound;     // +40
    std::string cinder;    // +48
    void load(Fields& f) override {
        f("m1_onlySpecial", onlyOne), f("m1_specialNum", sensor), f("m1_DeathType", death), f("m1_DeathSound", sound), f("m1_attachPack", cinder);
    }
};

struct KillOnHit final : Func, Killer {
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void loaded() override { funcs::setKillLines(*pack(), {0xf8, 0xf9, 0xfa, 0xfb}); }  // 0xb21c0
    void kill(bool on) override { on_ = on; }

    physics::Answer contact(const physics::Contact& c) override {  // 0xb23a0
        Pack& other = *c.other->pack->owner->rootPack();
        const Shared& s = data();
        if (other.kind() != 6 || !on_ || (s.onlyOne && !funcs::isSensor(s.sensor, c))) return physics::Answer::Stop;
        Func* const commentary = pack()->find("dwKillCommentary", false);
        if (s.death == 2) {
            if (!marked<IsBurning>(other.notes))
                if (const Ref<Pack> cinder = world.makeBatch(s.cinder)) funcs::ignite(other, *cinder, pack(), commentary, {}, false, 0);
        } else if (s.death == 3) {
            if (auto* custom = dynamic_cast<funcs::CustomCar*>(other.find("dp_CustomCar", false))) custom->crushed();  // 0xaf680
            other.setDamage(5, pack()->rootPack(), commentary);
        } else {
            other.setDamage(5);
        }
        if (const auto* sound = as<Resource>(s.sound.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
        return physics::Answer::Stop;
    }
    void state(StateHash& h) const override { Func::state(h), h.add(on_); }

private:
    bool on_ = true;  // +14
};

}  // namespace
RERUN_FUNC(cf_KillOnHit, Shared, KillOnHit);
}  // namespace rerun::world
