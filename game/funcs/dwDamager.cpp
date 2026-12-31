// What a driver throws by hand (the batches rh_Primary..., dwTennisThrower) hurts others with: a hard touch takes off what it is made of, eight a
// second at most
#include <cmath>

#include "funcs/car.h"
#include "funcs/match_parts.h"
#include "funcs/whose.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> onCar, onWorld;  // +34, +3c
    void load(Fields& f) override { f("soundHitCar", onCar), f("soundHitWorld", onWorld); }
};

class Damager final : public Func, public funcs::Owned {
public:
    using Func::Func;
    Pack* whose() const override { return by_.get(); }

    void runs(bool on) override {  // 0x60ba0
        if (!on) by_ = nullptr;
        Func::runs(on);
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0x60eb0
        if (message.kind == MessageKind::Spawned) by_ = delivery.from ? delivery.from->pack.get() : nullptr;
        else Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {
        if (static_cast<double>(c.speed) <= 6.0 || world.time() < again_) return physics::Answer::Go;
        again_ = static_cast<float>(static_cast<double>(world.time()) + 0.125);
        const Delivery there = deliveryOf(c);
        Pack& hit = *there.from->pack;
        const bool car = hit.kind() == 6;
        world.raise({4, &hit, there.from, {{there.place.position, {1, 0, 0, 0}}, {}, nullptr, nullptr}, 0});
        const Shared& s = static_cast<const Shared&>(*shared);
        if (const auto* sound = dynamic_cast<const Resource*>((car ? s.onCar : s.onWorld).get())) world.hear(*this, {&sound->data, there.place.position, {}});
        if (world.setup.rules.overdrive()) {  // HD 0x7cb94, PS2 0x296f10
            if (by_ && !by_->active) by_ = nullptr;
            if (hit.driven || hit.shared->damageScale)
                funcs::impact(hit, {0x1.999998p-3, 0, by_.get(), nullptr, false, false, physics::Pose{c.middle, physics::bringZ(c.normal)}}, -c.normal, 0.5f, 0);
            return physics::Answer::Go;
        }
        if (!car && !(c.other->still && hit.shared->brittle)) return physics::Answer::Go;
        if (by_ && !by_->active) by_ = nullptr;
        const auto off = static_cast<float>(world.materials.list.at(c.otherMaterial).ratio * 0.125);
        if (!(off > 0)) return physics::Answer::Go;
        if (funcs::shielded(hit)) return physics::Answer::Go;
        if (car && hit.life <= 0.8f) {
            if (auto* flags = dynamic_cast<FlagCarrier*>(hit.find("rh_flagHandler", false))) flags->loseFlag(nullptr, true);
            hit.life = 1;
        }
        const int points = (std::llrint(static_cast<double>(hit.life) / off) & 1) == 0;
        Object* weapon = nullptr;
        if (car) {
            if (!hit.lastDamage) hit.lastDamage.emplace().when = world.time();
            weapon = hit.lastDamage->weapon.get();
        }
        const Ref<Object> held = weapon;
        hit.setDamage(1, by_.get(), weapon, points);
        hit.setDamage(0);
        hit.hurt(hit.root(), off, by_.get(), weapon, there.place.position, c.normal);
        return physics::Answer::Go;
    }

    void drop() override { by_ = nullptr, Func::drop(); }
    void state(StateHash& h) const override { Func::state(h), h.add(by_), h.add(again_); }

private:
    Ref<Pack> by_;      // +14
    float again_ = 0;  // +18
};

}  // namespace

RERUN_FUNC(dwDamager, Shared, Damager);

}  // namespace rerun::world
