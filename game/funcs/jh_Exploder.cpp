// Makes its pack explode: when it is told to, or when another explosion touches it. Not while it is frozen, caught or hit: then as soon as that is over
#include "funcs/car.h"
#include "funcs/explosion.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

struct Exploder::Shared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    std::string explosion;                      // +34
    float sleep = 0;                            // +3c: after it has gone off
    bool endsPack = false, endsCar = false;     // +40, +41: its pack; the car that it hangs on
    bool chains = false;                        // +4c
    // PS2 0x2b9840 sets the fragile flag independently of the two thresholds.
    bool unread = false, fragile = false;
    float impactSpeed = 0, impactMass = 0;
    void load(world::Fields& f) override {
        f("m1_explosionPid", explosion), f("m1_sleepTime", sleep);
        f("m1_destroyPack", endsPack), f("m1_destroyRootCar", endsCar), f("m1_canChainReact", chains);
        f("m1_doRayTrace", unread), f("m1_fragile", fragile), f("m1_maxImpactSpeed", impactSpeed), f("m1_maxImpactMass", impactMass);
        if (world.setup.rules.overdrive()) {
            if (explosion == "jh_ExplosionMortar" || explosion == "jh_ExplosionMissile" || explosion == "jh_ExplosionRocketBooster")
                fragile = true;
            if (explosion == "jh_ExplosionTntShack") explosion = "jh_ExplosionNuclear";
        }
    }
};

const Exploder::Shared& Exploder::data() const { return static_cast<const Shared&>(*shared); }
bool Exploder::chains() const { return data().chains; }

void Exploder::drop() {
    by = nullptr, weapon = nullptr;
    Func::drop();
}

void Exploder::state(world::StateHash& h) const {
    Func::state(h);
    h.add(by), h.add(weapon), h.add(sleepsUntil_), h.add(frozen_), h.add(waits_);
    if (world.setup.rules.overdrive()) h.add(changesHands_);
}

void Exploder::packActive(bool active) {  // 0x105440
    if (active) sleepsUntil_ = world.time();
}
void Exploder::linksChanged() {
    if (frozen_ && pack()->rootPack()->damage == 0) thaw();
}

void Exploder::thaw() {
    if (packInactive) return;
    frozen_ = false;
    if (waits_) explode();
}

void Exploder::receive(const world::Message& message, const world::Delivery& delivery) {  // 0x1051b0
    if (message.kind == world::MessageKind::Command) {
        if (static_cast<uint8_t>(static_cast<const world::Command&>(message).command) == 0) explode();
    } else if (message.kind == world::MessageKind::Damage) {
        const auto& hurt = static_cast<const world::Damage&>(message);
        // PS2 0x2b9850, HD 0xf44a8. An unclaimed explosive belongs to the last driver to hurt it.
        if (world.setup.rules.overdrive() && hurt.damager && hurt.damager->driven) {
            if (!by || by.get() == pack()) changesHands_ = true;
            if (changesHands_) by = hurt.damager, weapon = nullptr;
        }
        const int state = hurt.newState;
        if (!frozen_) frozen_ = state >= 2 && state <= 4;
        else if (state == 0) world.after(data().sleep, {[](world::World&, Object* self, int) { static_cast<Exploder*>(self)->thaw(); }, this, 0});
    }
    Func::receive(message, delivery);
}

// PS2 0x2b9850. A driven pack trips it even when the impact is gentle.
physics::Answer Exploder::contact(const physics::Contact& c) {
    if (!world.setup.rules.overdrive() || !data().fragile || frozen_ || !pack()->isRoot()) return physics::Answer::Go;
    const world::Pack* other = c.other->owner->pack->rootPack();
    if (c.speed < 12 && !other->driven) return physics::Answer::Go;
    explode();
    return physics::Answer::Stop;
}

void Exploder::explode(world::Pack* car) {
    if (packInactive || world.time() < sleepsUntil_ || (world.setup.rules.overdrive() && pack()->damage == 5)) return;
    if (frozen_) {
        waits_ = true;
        return;
    }
    const Shared& s = data();
    sleepsUntil_ = static_cast<float>(static_cast<double>(world.time()) + s.sleep);
    int points = 0;
    if (const world::Ref<world::Pack> made = world.makeBatch(s.explosion)) {
        made->setPlace(worldPlace());
        if (auto* explosion = dynamic_cast<Explosion*>(made->find("jh_Explosion", false))) {
            made->activate();
            points = explosion->points();
            world::Pack* root = pack()->rootPack();
            explosion->by = !world.setup.rules.overdrive() && s.endsCar && root->kind() == 6 ? root : by ? by.get() : pack();
            explosion->weapon = weapon;
            if (car && !world.setup.rules.overdrive()) explosion->strike(*car);
        }
    }
    if (world.setup.rules.overdrive()) world.bursts.star(*pack());  // HD 0xf47b8
    if (world.setup.rules.overdrive()) {  // PS2 0x2b9440. The blast checks the root car in its contact handler.
        if (s.endsPack && pack()->active) pack()->setDamage(5, by.get(), weapon.get());
        return;
    }
    const auto end = [&](world::Pack& one) {
        if (one.kind() == 6)
            if (auto* custom = dynamic_cast<CustomCar*>(one.find("dp_CustomCar", false))) custom->crushed();  // 0xaf680
        one.setDamage(5, by.get(), weapon.get(), points);
    };
    world::Pack& own = *pack();
    if (&own == own.rootPack()) {
        if (s.endsCar || s.endsPack) end(own);
        return;
    }
    if (s.endsPack) end(own);
    if (s.endsCar && own.rootPack()->kind() == 6) end(*own.rootPack());
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Exploder, rerun::funcs::Exploder::Shared, rerun::funcs::Exploder);
}
