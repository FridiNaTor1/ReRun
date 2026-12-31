// DS2's shack full of dynamite (0xd65c0): a command, or an explosion that touches it, throws it up into the air; where it comes down it is squeezed,
// swells again and is ready for the next time.
#include <utility>

#include "funcs/arena.h"
#include "funcs/explosion.h"
#include "funcs/kill_commentary.h"
#include "funcs/throw.h"
#include "funcs/whose.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float speed = 0;                      // +34: upwards
    float squeezed = 0;                   // +38: seconds
    float bulge = 0, squeeze = 0;         // +3c, +40: how far its middle goes outwards, its top down
    physics::SpringGains swells;          // +44
    int32_t group = 0, number = 0;        // +4c, +50: the things in it that explode
    MessageList starts, stops;            // +54, +5c
    void load(Fields& f) override {
        float way = 0, fast = 0;
        f("m1_launchSpeed", speed), f("m1_stopTime", squeezed), f("m1_buldgeAmount", bulge), f("m1_compressAmount", squeeze);
        f("m1_reboundKs", way), f("m1_reboundKd", fast), swells = {way, fast};
        f("m1_tntGroupId", group), f("m1_tntNumber", number), f("m1_startMsgs", starts), f("m1_stopMsgs", stops);
    }
};

struct TntShack final : Func {
    using Func::Func;
    bool on = false, ready = false, stopping = false;  // +14, +15, +16
    float since = 0;                                   // +18
    Weak<Pack> killer;                                 // +1c
    Weak<Func> exploder, commentary;                   // +20, +24

    void loaded() override { funcs::setKillLines(*pack(), {216, 217, 218, 219}); }
    void drop() override { killer = nullptr, exploder = nullptr, commentary = nullptr, Func::drop(); }
    void state(StateHash& h) const override { Func::state(h), h.add(on), h.add(ready), h.add(stopping), h.add(since), h.add(killer); }

    void packActive(bool active) override {
        if (world.setup.rules.overdrive()) return;
        if (active) world.after(0, {[](World&, Object* self, int) { static_cast<TntShack*>(self)->begin(); }, this, 0});
        else on = false;
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Command) {
            const bool light = static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0;
            if (world.setup.rules.overdrive()) {  // PS2 0x2fb0a0
                if (!light) return;
                const auto* source = dynamic_cast<const funcs::Owned*>(delivery.sender);
                Pack* by = delivery.from ? funcs::whoseIs(*delivery.from->pack) : nullptr;
                blast(source ? source->whose() : by);
            } else if (on && ready && light) {
                killer = funcs::whoseIs(*delivery.from->pack);
                launch();
            }
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const Pack& other = *c.other->pack->owner->rootPack();
        if (world.setup.rules.overdrive()) {
            if (c.speed > 32 && pack()->body->rest == physics::Rest::Asleep) blast(funcs::whoseIs(other));
            return physics::Answer::Go;
        }
        if (ready) {
            if (!other.find("jh_Explosion", false)) return physics::Answer::Go;
            launch();
            return physics::Answer::Stop;
        }
        if (stopping) return physics::Answer::Go;
        if (other.kind() == 1 && other.body->contactClass == 3) {
            const V3 speed = worldSpeed().linear, down = world.gravity();
            if (static_cast<double>(down.x) * speed.x + static_cast<double>(speed.y) * down.y + static_cast<double>(speed.z) * down.z > 0) stop();
        }
        return Func::contact(c);
    }

    void step() override {  // 0xd6010
        if (!on || !stopping) return;
        const Shared& s = data();
        physics::SoftBody* soft = world.space->softBodies().bend(root());
        if (s.squeezed <= static_cast<double>(world.time()) - since) {
            ready = true, stopping = false;
            if (soft && soft->priority < 3) soft->priority = 2, soft->setForce(s.swells);
            return;
        }
        if (!soft) return;
        const float top = -s.squeeze, middle = static_cast<float>(static_cast<double>(top) * 0.5);
        physics::SoftPoints by{{0, physics::SoftForm::Block}, std::vector<V3>(27)};
        for (size_t i = 0; i < 9; i++) {
            by.at[9 + i] = {(static_cast<int>(i / 3) - 1) * static_cast<double>(s.bulge), (static_cast<int>(i % 3) - 1) * static_cast<double>(s.bulge), middle};
            by.at[18 + i].z = top;
        }
        soft->push(by, physics::f32(soft->spring.way / (world.space->softBodies().time.rate - soft->spring.speed)));
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }
    physics::Frame& root() const { return *pack()->rootPack()->root().body; }

    void begin() {  // 0xd6710
        if (packInactive) return;
        on = ready = true, stopping = false;
        world.space->swapJoint(root(), physics::JointKind::Rigid);
        exploder = pack()->find("jh_Exploder", false);
        commentary = pack()->find("dwKillCommentary", false);
        if (!commentary) return;
        const auto tell = [&](Func* one) {
            if (auto* explodes = dynamic_cast<funcs::Exploder*>(one)) explodes->by = nullptr, explodes->weapon = commentary.get();
        };
        tell(exploder.get());
        for (Pack* tnt : funcs::findTargets(world, data().group, data().number)) tell(tnt->find("jh_Exploder", false));
    }

    // PS2 0x2fae70 keeps the slide joint. A second command works even
    // when its spring brought it home without a collision with the ground.
    void blast(Pack* by) {
        world.space->wake(*pack()->body);
        physics::pushToSpeed(root(), {{0, 0, -world.gravity().z}, {}}, 2);
        auto& soft = world.space->softBodies().force(root());
        if (soft.priority < 3) soft.priority = 2, soft.setSpring(8, 0);
        soft.grow({4, 4, 0.125});
        if (soft.priority < 3) soft.setSpring(4, 0);
        if (auto* charge = dynamic_cast<funcs::Exploder*>(pack()->find("jh_Exploder", false))) {
            charge->by = by;
            charge->weapon = pack()->find("dwKillCommentary", false);
        }
        send(data().starts, &pack()->rootPack()->root());
    }

    void launch() {  // 0xd6290
        ready = false;
        world.space->swapBack(root());
        world.after(0.01f, {[](World&, Object* self, int) { static_cast<TntShack*>(self)->push(); }, this, 0});
        if (auto* explodes = dynamic_cast<funcs::Exploder*>(exploder.get())) explodes->by = killer.get(), explodes->weapon = commentary.get();
        send(data().starts, &pack()->rootPack()->root());
    }

    void push() {  // 0xd5f50
        if (packInactive) return;
        const physics::f32 mass = physics::wholeBody(root()).bundledMass;
        world.space->push(root(), {{0, 0, static_cast<double>(mass) * data().speed * physics::f32(1.0 / world.stepLength())}, {}});
    }

    void stop() {  // 0xd6520
        stopping = true, since = world.time();
        funcs::holdStill(*pack()->rootPack());
        world.space->swapJoint(root(), physics::JointKind::Rigid);
        if (physics::SoftBody* soft = world.space->softBodies().bend(root()); soft && soft->priority < 3) soft->priority = 2, soft->setForce({500, 1});
        world.after(0.01f, {[](World&, Object* object, int) {  // 0xd63f0
                                auto& self = *static_cast<TntShack*>(object);
                                if (self.packInactive) return;
                                self.killer = nullptr;
                                self.send(self.data().stops, &self.pack()->rootPack()->root());
                            },
                            this, 0});
    }
};

}  // namespace

RERUN_FUNC(jh_TntShack, Shared, TntShack);

}  // namespace rerun::world
