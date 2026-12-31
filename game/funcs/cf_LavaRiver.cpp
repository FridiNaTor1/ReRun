// Lava (0xb7650): sets fire to what can burn and touches it. In a pit of it a car goes down as in a bog (funcs/sinking.h); beside
// that there are only flames at the surface now and then
#include <algorithm>
#include <cmath>
#include <numbers>

#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/cinder.h"
#include "funcs/kill_commentary.h"
#include "funcs/marks.h"
#include "funcs/sinking.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/way.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string flame, cinder;  // +34, +4c
    Ref<Object> enters, sucks;  // +3c, +44
    bool pit = false;           // +54
    void load(Fields& f) override {
        f("m1_spawnFlame", flame), f("m1_SoundEnter", enters), f("m1_SoundSuck", sucks);
        f("m1_attachPack", cinder), f("m1_UseBogFunctionality", pit);
    }
};

struct LavaRiver final : funcs::Sinking {
    using Sinking::Sinking;

    void load(Fields& f) override {
        float surface = 0, death = 0;  // +14, +18: nothing reads them, the times are fixed
        f("m0_surfaceTime", surface), f("m0_deathTime", death);
    }
    void loaded() override { funcs::setKillLines(*pack(), {232, 233, 234, 235}); }

    physics::Answer contact(const physics::Contact& c) override {
        if (world.setup.rules.overdrive()) {  // HD 0x17154, PS2 0x25b1c0
            if (c.otherShape->byte(0x0f) & 0x11) return physics::Answer::Go;
            Pack& hit = *c.other->pack->owner->rootPack();
            if (hit.driven) {  // back towards the road with one turn over
                const physics::Pose& from = hit.root().place();
                physics::V3 turn;
                physics::turnBetween(physics::axisZ(from.turn), {0, 0, 1}, turn);
                turn = turn * ((1 - 2 * std::numbers::pi / std::max(0.0625, std::sqrt(dot(turn, turn)))) / 1.75);
                funcs::thrownBack(hit, landingOnPath(world, c.otherPoint) - from.position, 1 / 3.5, 0.875, turn, 0.25);
                world.space->ignore(*hit.body, *pack()->body, 1);
                if (Camera* camera = world.cameraOf(&hit)) camera->standStillFor(1.75, 2);
            }
            funcs::jolt(hit, {0x1.999998p-1, 5, nullptr, damages()}, c.point);
            return physics::Answer::Stop;
        }
        if (c.otherShape->byte(0x0f) & 0x10) return physics::Answer::Go;
        Pack& other = *c.other->pack->owner;
        if ((other.kind() != 6 && !marked<CanBurn>(other.notes)) || holds(other)) return physics::Answer::Stop;
        if (Func* comment = damages(); comment && !marked<IsBurning>(other.notes))
            if (const Ref<Pack> cinder = world.makeBatch(data().cinder)) funcs::ignite(other, *cinder, pack(), comment, {}, false, points());
        const physics::V3 at = deliveryOf(c).place.position;
        if (data().pit) {
            if (worldPoint().z < c.other->pose.position.z) return physics::Answer::Stop;
            hold(other, data().enters, at);
        } else if ((world.ticks() & 7) == 0 && std::abs(funcs::aside(world.random)) * 100 > 50) {
            blow(data().flame, at);
        }
        warn(other);
        return physics::Answer::Stop;
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Func* damages() const { return pack()->find("dwKillCommentary", false); }
    void afloat(const physics::V3& at) override {
        if (data().pit) blow(data().flame, at);
    }
    void goesDown(const physics::V3& at) override { play(data().sucks, at); }
    Pack* damager() const override { return pack(); }
    int points() const override { return 32; }
};

}  // namespace

RERUN_FUNC(cf_LavaRiver, Shared, LavaRiver);

}  // namespace rerun::world
