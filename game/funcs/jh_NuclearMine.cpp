// The nuclear mine: lies until its time is up, sparks run along its fuse, and a car that touches it sets it off once it is armed. It also goes off when
// it, or the car that still carries it, is wrecked
#include "funcs/chance.h"
#include "funcs/explosion.h"
#include "funcs/weapon.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct MineShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float arms = 0, fuse = 0;           // +34, +38: from when it is thrown
    std::string spark;                  // +3c
    int32_t sparks = 0;                 // +44: in each step
    physics::V3 speed, spread;          // +48, +54
    world::MessageList lit, detonated;  // +60, +68
    void load(world::Fields& f) override {
        f("m1_armTime", arms), f("m1_fuseTime", fuse), f("m1_fuseSparkPid", spark), f("m1_fuseSparkCount", sparks);
        f("m1_sparkSpeedBase", speed), f("m1_sparkSpeedOffset", spread), f("m1_activateMessages", lit), f("m1_detonateMessages", detonated);
        if (world.setup.rules.overdrive()) {
            sparks = 5;
            speed = {0, 0, 5};
            spread = {5, 5, 1};
        }
    }
};

class Mine final : public world::Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xed510
        if (active) return world.after(0.1f, {[](world::World&, Object* self, int) { static_cast<Mine*>(self)->begin(); }, this, 0});
        ready_ = false;  // 0xed030
        listen(nullptr);
        world.forget(this, &explode);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xed2a0
        if (message.kind == world::MessageKind::Command) {
            if (!ready_) return;
            if (!lit_ && static_cast<uint8_t>(static_cast<const world::Command&>(message).command) == 0) light();
        } else if (message.kind == world::MessageKind::Damage) {
            if (!ready_) return;
            const auto& damage = static_cast<const world::Damage&>(message);
            const bool own = damage.victim.get() == pack();
            // While it is carried: what happens to those that carry it. A wreck counts only of the one that it all hangs on
            if (lit_ ? own && (damage.newState == 3 || damage.newState == 5)
                     : !own && (damage.newState == 3 || (damage.newState == 5 && damage.victim.get() == carrier_.get())))
                explode(world, this, 0);
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const world::Pack& other = *deliveryOf(c).from->pack;
        if (ready_ && lit_ && other.active && other.kind() == 6 && data().arms <= static_cast<double>(world.time()) - since_) explode(world, this, 0);
        return physics::Answer::Go;
    }

    void step() override {  // 0xed100
        if (!ready_ || !lit_) return;
        const Shared& s = data();
        const double burnt = (static_cast<double>(world.time()) - since_) / s.fuse;
        const physics::V3 end{(1.0 - (burnt + burnt)) * half_.x + centre_.x, centre_.y, centre_.z};
        const physics::Pose place{physics::softPoint(*frame->body, end), {}};
        for (int i = 0; i < s.sparks; i++) {
            const physics::V3 speed = aside(world.random, s.speed, {s.spread.y, s.spread.y, s.spread.z});  // y twice there too
            throwBatch(world, s.spark, place, {speed, {}});
        }
    }

    void drop() override {
        carrier_ = nullptr;
        Func::drop();
    }
    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(lit_), h.add(since_), h.add(centre_), h.add(half_), h.add(exploder_), h.add(carrier_);
    }

private:
    using Shared = MineShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    void listen(world::Pack* to) {
        if (carrier_) listenTo(*carrier_, false);
        carrier_ = to;
        if (to) listenTo(*to, true);
    }

    void begin() {  // 0xed410
        if (packInactive) return;
        ready_ = true, lit_ = false;
        if (world::Pack* root = pack()->rootPack(); root != pack()) listen(root);
        const auto shape = world.space->softBodies().shape(*frame->body);
        centre_ = shape->centre, half_ = shape->half;
        exploder_ = dynamic_cast<Exploder*>(pack()->find("jh_Exploder", false));
    }

    void light() {  // 0xed070
        lit_ = true;
        since_ = world.time();
        listen(nullptr);
        world.after(data().fuse, {&explode, this, 0});
        world.send(lists().lit, this, frame.get(), nullptr);
    }

    static void explode(world::World& world, Object* object, int) {  // 0xecf90
        auto* self = static_cast<Mine*>(object);
        if (self->packInactive) return;
        if (self->exploder_) self->exploder_->explode();
        world.send(self->lists().detonated, self, self->frame.get(), nullptr);
    }

    bool ready_ = false, lit_ = false;  // +14, +15
    float since_ = 0;                   // +18
    physics::V3 centre_, half_;         // +1c, +28: of its shape at rest
    world::Weak<Exploder> exploder_;    // +34
    world::Ref<world::Pack> carrier_;   // +38
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_NuclearMine, rerun::funcs::MineShared, rerun::funcs::Mine);
}
