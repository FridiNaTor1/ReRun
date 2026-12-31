// A bog or moat (0x8a760). Under Overdrive it throws a driver back towards a path after sinking.
#include "funcs/kill_commentary.h"
#include "funcs/sinking.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> enters, sucks;  // +34, +3c
    std::string bubble;         // +44
    void load(Fields& f) override { f("m1_SoundEnter", enters), f("m1_SoundSuck", sucks), f("m1_bubblePid", bubble); }
};

struct Bog final : funcs::Sinking {
    using Sinking::Sinking;

    void load(Fields& f) override {
        float surface = 0, death = 0;  // +14, +18: nothing reads them, the times are fixed
        f("m_l0_surface_time", surface), f("m_l0_death_time", death);
    }
    void loaded() override { funcs::setKillLines(*pack(), {264, 265}); }

    physics::Answer contact(const physics::Contact& c) override {
        // PS2 0x260f00 checks the driven bit, including loose flags.
        const bool later = world.setup.rules.overdrive();
        const auto through = later ? physics::Answer::Ignore : physics::Answer::Stop;
        if (!later && (c.otherShape->byte(0x0f) & 0x10)) return physics::Answer::Go;
        Pack& car = *c.other->pack->owner;
        if (!car.isRoot() || (later ? !car.driven : car.kind() != 6) || holds(car)) return through;
        if (!(c.other->pose.position.z <= worldPoint().z)) return through;
        const physics::V3 at = deliveryOf(c).place.position;
        hold(car, data().enters, at);
        blow(data().bubble, at);
        warn(car);
        return through;
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void rises(const physics::V3& at) override { play(data().enters, at); }
    void goesDown(const physics::V3& at) override { play(data().sucks, at), blow(data().bubble, at); }
    int points() const override { return 5; }
};

}  // namespace

RERUN_FUNC(dp_bog, Shared, Bog);

}  // namespace rerun::world
