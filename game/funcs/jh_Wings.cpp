// Something on both sides of a car for its time: the later versions' wings, which the ramps of the space arenas give (jh_Glider). On the Xbox once the guns of
// the gunship: no pack of its disc has the names it asks for, and what is left is that the whole weapon falls off after its time
#include "funcs/car.h"
#include "funcs/flight.h"
#include "funcs/mount.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::V3;

struct WingsShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    std::string left, right;        // +34, +3c
    float sizeTime = 0;             // +44
    float seconds = 0;              // +48
    bool fallsWhenLanded = false;   // +4c
    float landed = 0;               // +50: seconds on the ground
    void load(world::Fields& f) override {
        f("m1_leftWingPid", left), f("m1_rightWingPid", right), f("m1_sizeTime", sizeTime), f("m1_lifeTime", seconds);
        f("m1_detachOnLanding", fallsWhenLanded), f("m1_landingTime", landed);
    }
};

class Wings final : public world::Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xe1500
        if (active) {
            world.after(0, {&grow, this, 0});
            return;
        }
        ready_ = false;  // 0xe14c0
        drops();
        world.forget(this, &grow), world.forget(this, &fold), world.forget(this, &fall);
    }

    void step() override {  // 0xe1450
        if (!ready_ || !data().fallsWhenLanded) return;
        const physics::Frame* on = pack()->root().body->parent;
        Car* const wheels = on ? carOf(*on->owner->pack) : nullptr;
        const V3 ground = wheels ? wheels->ground() : V3{};
        if (ground.z * ground.z + ground.y * ground.y + ground.x * ground.x == 0) {
            onGround_ = false;
        } else if (!onGround_) {
            onGround_ = true;
            since_ = world.time();
        } else if (data().landed < static_cast<double>(world.time()) - since_) {
            fold(world, this, 0);
        }
    }

    void smoke(bool on) {
        for (const world::Weak<world::Pack>& wing : wings_)
            if (wing && wing->active)
                if (world::Func* trail = wing->find("dwSmokeTrail", false)) trail->turn(on ? Switch::On : Switch::Off);
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(onGround_), h.add(since_);
        for (const auto& wing : wings_) h.add(wing);
    }

private:
    const WingsShared& data() const { return static_cast<const WingsShared&>(*shared); }

    static void grow(world::World& world, Object* object, int) {  // 0xe0fe0
        auto* self = static_cast<Wings*>(object);
        if (self->packInactive) return;
        const physics::Frame* on = self->pack()->root().body->parent;
        if (!on) return;
        world::Pack& car = *on->owner->pack;
        self->ready_ = true, self->onGround_ = false;
        const WingsShared& s = self->data();
        // Where the car has places for arms, else at its middle, but hanging on this pack's frame
        world::Frame *left = self->frame.get(), *right = left;
        physics::Pose leftAt = car.root().place(), rightAt = leftAt;
        for (const world::Ref<world::Func>& func : car.funcs)
            if (const auto* mount = dynamic_cast<const Mount*>(func.get())) {
                if (mount->data().place == 5) left = mount->frame.get(), leftAt = mount->worldPlace();
                else if (mount->data().place == 6) right = mount->frame.get(), rightAt = mount->worldPlace();
            }
        self->hang(s.left, *left, leftAt);
        self->hang(s.right, *right, rightAt);
        for (const world::Weak<world::Pack>& wing : self->wings_) growOut(*wing, s.sizeTime), wing->hidden = false;
        world.after(s.seconds, {&fold, self, 0});
    }
    void hang(const std::string& batch, world::Frame& on, const physics::Pose& at) {
        const world::Ref<world::Pack> wing = throwBatch(world, batch, at, {});
        if (!wing) return;
        wing->sendSpawned(frame.get(), this);
        wings_.push_back(wing.get());
        wing->attachLater(on, {pointBack(on.place(), at.position), turnFromTo(on.place().turn, at.turn)});
    }

    static void fold(world::World& world, Object* object, int) {  // 0xe0e40
        auto* self = static_cast<Wings*>(object);
        if (self->packInactive) return;
        self->ready_ = false;
        for (const world::Weak<world::Pack>& wing : self->wings_)
            if (wing) shrink(*wing, {0, 0, 0}, self->data().sizeTime);
        world.forget(self, &grow), world.forget(self, &fold), world.forget(self, &fall);
        world.after(self->data().sizeTime, {&fall, self, 0});
    }
    static void fall(world::World&, Object* object, int) { static_cast<Wings*>(object)->drops(); }
    void drops() {  // 0xe0ce0
        for (const world::Weak<world::Pack>& wing : wings_)
            if (wing && wing->active) wing->detachLater(true);
        wings_.clear();
        if (frame && frame->pack) pack()->detachLater(true);
    }

    bool ready_ = false, onGround_ = false;       // +14, +15
    float since_ = 0;                             // +18
    std::vector<world::Weak<world::Pack>> wings_;  // +1c
};

}  // namespace

void smokeFromWings(world::Pack& glider, bool on) {
    if (auto* wings = dynamic_cast<Wings*>(glider.find("jh_Wings", false))) wings->smoke(on);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Wings, rerun::funcs::WingsShared, rerun::funcs::Wings);
}
