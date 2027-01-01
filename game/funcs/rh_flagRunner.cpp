// A flag that lies or runs about (0x7db50): a car that touches it takes it. In Overdrive (PS2 0x1fdc20) it flies into the car first
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/opening.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

constexpr int kMost = 4;
constexpr double kNotBefore = 0.5;  // seconds, in which it passes through everybody
constexpr double kNotBeforeThrower = 5;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> pickedUp, thrown;  // +34, +3c
    int32_t cents = 0;             // of a coin; a flag of the later versions has 1
    void load(Fields& f) override {
        f("l1_pickedUpSound", pickedUp);
        f("l1_thrownSound", thrown);
        if (f.has("l1_coinValue")) f("l1_coinValue", cents);
    }
};

template <typename T>
bool marked(const Pack& pack) {
    const auto* mark = pack.notes.find<T>();
    return mark && mark->on;
}

struct FlagRunner : Func, LooseFlag {
    using Func::Func;
    bool later() const { return world.setup.rules.overdrive() || world.setup.coins(); }  // the original has no coins: these are taken as the later versions take everything
    bool taken = false;  // +18
    float since = 0;     // +20: when it was made; Overdrive: or when it began to fly
    // Overdrive: into whose hands it flies, and from where as he sees it (+28)
    Weak<Func> taker;
    V3 offset;

    void runs(bool on) override {  // 0x7d870
        if (!on) return;
        taken = false;
        since = world.time();
        cents = world.setup.coins() ? static_cast<const Shared&>(*shared).cents : 0;  // the later versions' flag says 1
        if (cents && hangs) return;
        // Both initial and thrown flags enter at PS2 0x2009f0. Wake
        // after entry, even at zero speed. Some places are high in the air.
        if (later()) world.space->wake(*pack()->body);
    }
    bool flies() const override { return static_cast<bool>(taker); }
    float liesFor() const override { return world.time() - since; }
    void sound(const Ref<Object>& which, const physics::V3& at) const {
        if (const auto* sound = as<Resource>(which.get())) world.hear(*this, {&sound->data, at, {}});
    }
    void thrown(const physics::V3& from) override { sound(static_cast<const Shared&>(*shared).thrown, from); }

    physics::Answer contact(const physics::Contact& c) override {  // 0x7dd50
        Pack& other = *c.other->pack->owner->rootPack();
        Pack& own = *pack();
        if (!(other.active && other.kind() == 6) && other.kind() != 5) return physics::Answer::Go;
        if (world.opening || marked<IsFrozen>(own)) return physics::Answer::Go;
        const bool overdrive = later();
        if (overdrive ? &other == thrower.get() && world.time() < since + kNotBeforeThrower : world.time() < since + kNotBefore) return physics::Answer::Stop;
        Func* const hands = other.find("rh_flagHandler", false);
        auto* const carrier = dynamic_cast<FlagCarrier*>(hands);
        if (!carrier || carrier->flagsCarried() >= kMost || marked<CannotPickUpFlags>(other)) return physics::Answer::Go;

        world.space->fade(*own.body, true);
        if (overdrive) {
            if (cents) world.space->wake(*own.body);
            if (!cents || other.player) sound(static_cast<const Shared&>(*shared).pickedUp, worldPoint());  // PS2 0x1fdc20: in 52 Pickup only for a player
            own.notes.get<DriverCues>().bits |= DriverCues::kThreatened;
            offset = frame->place().position - hands->worldPoint();
            since = world.time();
            taker = hands;
            world.eachStep({[](World&, Object* self, int) { static_cast<FlagRunner&>(*self).fly(); }, this, 0});
            return physics::Answer::Stop;
        }
        carrier->takeFlag();
        taken = true;
        if (auto* const from = dynamic_cast<FlagSpawner*>(spawner.get())) from->taken(own);
        sound(static_cast<const Shared&>(*shared).pickedUp, worldPoint());
        please(other);
        own.deactivate();
        return physics::Answer::Stop;
    }
    static void please(Pack& car) {
        uint32_t& cues = car.notes.get<DriverCues>().bits;
        cues = (cues & ~DriverCues::kPleased) | 2u << DriverCues::kPleasedShift | DriverCues::kTookFlag;
    }

    // PS2 0x1fd5e0: in a high arc to the car, nearly half a second long, which it then shakes
    void fly() {
        const Ref<Func> hands = taker.get();
        auto* const carrier = dynamic_cast<FlagCarrier*>(hands.get());
        if (!acts()) return land();
        if (!carrier || !hands->acts()) {
            world.space->fade(*pack()->body, false);
            return land();
        }
        physics::Frame& own = *frame->body;
        physics::Frame& car = *hands->frame->body;
        const f32 part = (static_cast<double>(world.time()) - since) * 2.0;
        if (part < 0.875) {
            const physics::Pose there = hands->worldPlace();
            const double left = 1.0 - part;
            V3 place = there.position + offset * left, speed = physics::speedAt(car, there.position) - offset * 2.0;
            place.z += (part - part * part) * 16.0;
            speed.z += (1.0 - part * 2.0) * 32.0;
            physics::pushInWorld(own, {physics::springPull(place - own.pose.position, own.speed.linear - speed, 8, 1),
                                       physics::springPull(physics::axisAngle(physics::turnOver(own.pose.turn, there.turn)), own.speed.angular - car.speed.angular, 3, 0.5)}, 7);
            return;
        }
        if (cents) carrier->takeCents(cents);
        else carrier->takeFlag();
        Pack& other = *hands->pack()->rootPack();
        if (physics::SoftBody* body = world.space->softBodies().bend(car)) {
            physics::SoftPoints points = body->rest({0, physics::SoftForm::Curved});
            points.at[0].y *= 1.5, points.at[1].y *= 1.5, points.at[2].z = points.at[0].z;
            body->pullTo(points, 12, 0);
        }
        if (!cents || other.player) sound(static_cast<const Shared&>(*shared).pickedUp, own.pose.position);
        please(other);
        land();
        taken = true;
        if (auto* const list = dynamic_cast<FlagSpawner*>(spawner.get())) list->taken(*pack());
        pack()->deactivate();
    }
    void land() {
        taker = {};
        world.endEachStep(this);
    }
    void drop() override {
        spawner = {}, taker = {}, thrower = {};
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(taken), h.add(since), h.add(spawner);
        if (later()) h.add(thrower), h.add(taker), h.add(offset);
    }
};

}  // namespace

RERUN_FUNC(rh_flagRunner, Shared, FlagRunner);

}  // namespace rerun::world
