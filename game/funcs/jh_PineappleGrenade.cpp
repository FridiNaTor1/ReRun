// The grenade: its handle flies off when it is thrown, it bounces, and explodes when its time is up or when it touches a car that is not the thrower's
#include "funcs/explosion.h"
#include "funcs/grenade.h"
#include "funcs/throw.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct GrenadeShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float fuse = 0;                        // +34: from when it is thrown
    std::string handle;                    // +38
    physics::V3 handlePlace;               // +40
    float handleDelay = 0;                 // +4c: never read, it is 0.05
    physics::V3 handleSpeed, handleTurning;  // +50, +5c: added to its own, seen from it
    float hard = 0;                        // +68: faster than this it is heard to bounce
    world::Ref<world::Object> bounce;      // +6c
    void load(world::Fields& f) override {
        f("m1_fuseTime", fuse), f("m1_handlePid", handle), f("m1_handleAttachPos", handlePlace), f("m1_handleLaunchTime", handleDelay);
        if (world.setup.rules.overdrive()) fuse = 4;
        f("m1_handleLinLaunch", handleSpeed), f("m1_handleAngLaunch", handleTurning), f("m1_bounceThreshold", hard), f("m1_bounceSound", bounce);
    }
};

class Grenade final : public world::Func {
public:
    using Func::Func;

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xecdd0
        if (message.kind == world::MessageKind::Spawned) {
            exploder_ = dynamic_cast<Exploder*>(pack()->find("jh_Exploder", false));
            if (exploder_) {
                exploder_->by = delivery.from ? delivery.from->pack->rootPack() : nullptr;
                exploder_->weapon = dynamic_cast<world::Func*>(delivery.sender);
            }
            if (!flies_) giveHandle();  // a recovered shot has already shed its handle
            bounced_ = 0;
        } else if (message.kind == world::MessageKind::Command && static_cast<uint8_t>(static_cast<const world::Command&>(message).command) == 0) {
            flies_ = true;  // 0xecd80
            if (handle_ && handle_->active) {  // 0xeccf0
                handle_->detachLater(false);
                world.after(0.05f, {[](world::World&, Object* self, int) { static_cast<Grenade*>(self)->throwHandle(); }, this, 0});
            }
            schedule(data().fuse);
        }
        Func::receive(message, delivery);
    }

    float remaining() const { return expires_ - world.time(); }

    void restoreFuse(float seconds) {
        if (remaining() == seconds) return;
        world.forget(this, &explode);
        flies_ = true;
        schedule(seconds);
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (!flies_) return physics::Answer::Go;
        const Shared& s = data();
        // The original waits for a quarter of the sound's +10 between two, which is 0 in every sound
        if (0 < static_cast<double>(world.time()) - bounced_ && s.hard < c.speed) {
            bounced_ = world.time();
            if (const auto* sound = dynamic_cast<const world::Resource*>(s.bounce.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
        }
        const world::Pack& other = *deliveryOf(c).from->pack->rootPack();
        if (other.active && other.kind() == 6 && exploder_ && &other != exploder_->by.get()) {
            world.forget(this, &explode);
            explode(world, this, 0);
        }
        return physics::Answer::Go;
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(flies_), h.add(bounced_), h.add(handle_), h.add(exploder_);
    }

private:
    using Shared = GrenadeShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    static void explode(world::World&, Object* object, int) {  // 0xec8f0
        const auto* self = static_cast<Grenade*>(object);
        if (!self->packInactive && self->pack()->active && self->exploder_) self->exploder_->explode();
    }

    void schedule(float seconds) {
        // Keep the same rounded deadline as World::after. Its queue
        // already contributes that time to the simulation checksum.
        expires_ = static_cast<float>(static_cast<double>(world.time()) + seconds);
        world.after(seconds, {&explode, this, 0});
    }

    void giveHandle() {  // 0xeca70
        const world::Ref<world::Pack> made = throwBatch(world, data().handle, worldPlace(), worldSpeed());
        handle_ = made.get();
        if (made) made->attachLater(*frame, {data().handlePlace, {}});
    }

    void throwHandle() {  // 0xecbe0
        if (packInactive || !handle_ || !handle_->active) return;
        physics::Motion speed = worldSpeed();
        const physics::Q4 turn = worldPlace().turn;
        speed.linear += rotate(turn, data().handleSpeed);
        speed.angular += rotate(turn, data().handleTurning);
        throwWith(*handle_, speed, 9);
    }

    bool flies_ = false;               // +14
    float expires_ = 0;           // deadline for host updates
    float bounced_ = 0;                // +18
    world::Weak<world::Pack> handle_;  // +1c
    world::Weak<Exploder> exploder_;   // +20
};

}  // namespace

float grenadeFuse(const world::Pack& pack) {
    const auto* grenade = dynamic_cast<const Grenade*>(pack.find("jh_PineappleGrenade", false));
    return grenade ? grenade->remaining() : 0;
}

void restoreGrenadeFuse(world::Pack& pack, float seconds) {
    if (auto* grenade = dynamic_cast<Grenade*>(pack.find("jh_PineappleGrenade", false))) grenade->restoreFuse(seconds);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_PineappleGrenade, rerun::funcs::GrenadeShared, rerun::funcs::Grenade);
}
