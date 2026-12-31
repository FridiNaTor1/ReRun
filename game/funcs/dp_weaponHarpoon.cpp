// The harpoon gun: one harpoon after the other, which hangs at its front until it is shot
#include <algorithm>
#include <cmath>

#include "funcs/harpoon.h"
#include "funcs/later_aim.h"
#include "funcs/marks.h"
#include "funcs/pull.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct GunShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string shown, harpoon;                      // +60, +68
    int32_t uses = 0;                                // +70
    world::Ref<world::Object> shot, empty, loading;  // +74, +7c, +84
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_DummyHarpoon", shown), f("m1_Harpoon", harpoon), f("m1_MaxUses", uses);
        if (world.setup.rules.overdrive()) between = 2.5f;  // Harpoon interval at +34 in the later packs
        f("m1_soundFire", shot), f("m1_soundMissFire", empty), f("loadSound", loading);
    }
};

class Gun final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    int32_t capacity() const { return world.setup.rules.overdrive() ? 8 : data().uses; }  // PS2 0x281020, HD 0x662a0: whatever the file says
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(capacity())}; }  // 0xa25e0
    int killLine() override { return 0x101; }  // 0xa2600
    double score(world::Pack* target, float wish, float reach) override { return waits_ ? 0 : Weapon::score(target, wish, reach); }  // 0xa2550

    void runs(bool on) override {  // 0xa3230
        if (on) begin();
        else shown_ = nullptr;
        Weapon::runs(on);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xa30a0
        if (message.kind != world::MessageKind::SetSwitch) return Func::receive(message, delivery);
        if (static_cast<const world::SetSwitch&>(message).value != 1) return;
        if (!waits_) shoot();
        else if (pack()->player) hear(data().empty, worldPoint());
    }

    void step() override {  // 0xa29d0
        if (pack()->rootPack()->damage == 4) return;
        const Way way = towards();
        pack()->setSignal(1, static_cast<float>(way.turn));
        pack()->setSignal(2, static_cast<float>(way.lift));
    }

    void drop() override {
        Weapon::drop();
        shown_ = nullptr;
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(left_), h.add(waits_), h.add(shown_);
    }

private:
    const GunShared& data() const { return static_cast<const GunShared&>(*shared); }
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
    }

    struct Way {
        f32 turn, lift;
        double speed;
    };
    Way towards() const {  // 0xa28c0
        const world::Pack* at = target();
        if (!at) return {0, 0, common().shotSpeed};
        const physics::Pose& own = pack()->root().place();
        if (world.setup.rules.overdrive()) {  // PS2 0x281da0, HD 0x657e8: lead with both root velocities.
            const V3 velocity = throwAt(*pack()->rootPack(), own.position, pack()->root().speed().linear, *at, at->root().speed().linear, common().shotSpeed);
            const V3 way = rotateBack(own.turn, velocity);
            return {std::clamp(physics::arcTangent(way.y, way.x), -0.375, 0.375),
                    std::clamp(physics::arcTangent(way.z, std::sqrt(way.y * way.y + way.x * way.x)), -0.375, 0.375),
                    std::sqrt(dot(way, way))};
        }
        const V3 way = rotateBack(own.turn, aim(own.position, *at, 0));
        constexpr double kTurn = 0.325f, kLift = 0.375;
        return {std::clamp(physics::arcTangent(way.y, way.x), -kTurn, kTurn),
                std::clamp(physics::arcTangent(way.z, std::sqrt(way.y * way.y + way.x * way.x)), -kLift, kLift), common().shotSpeed};
    }

    void begin() {  // 0xa3120
        left_ = capacity();
        if (const world::Ref<world::Pack> made = world.makeBatch(data().shown)) {
            shown_ = made;
            physics::Pose place = worldPlace();
            const V3 way = axisX(place.turn);
            const f32 z = way.z * 1.5;
            V3& p = place.position;
            p = {p.x + way.x * 1.5, p.y + way.y * 1.5, static_cast<double>(p.z) + z};
            const physics::Pose& own = frame->place();
            const physics::Pose rest{pointBack(own, p), turnFromTo(own.turn, place.turn)};
            made->setPlace(place);
            made->activate();
            made->attachLater(*frame, rest);
        }
        reload();
        comeOut(*pack());
    }

    void reload() {  // 0xa2c40
        if (packInactive) return;
        if (pack()->rootPack()->damage == 4) return reloadLater();
        waits_ = false;
        if (!shown_) return;
        shown_->standAside(false);
        shown_->hidden = false;
        shown_->notes.get<world::CountsForSize>().on = true;
        if (pack()->rootPack()->player) hear(data().loading, worldPoint());
    }

    void reloadLater() {
        world.after(common().between, {[](world::World&, Object* self, int) { static_cast<Gun*>(self)->reload(); }, this, 0});
    }

    void shoot() {  // 0xa2d70
        if (!shown_) return;
        shown_->standAside(true);
        shown_->hidden = true;
        shown_->notes.get<world::CountsForSize>().on = false;
        const world::Ref<world::Pack> car = pack()->rootPack();
        const bool later = world.setup.rules.overdrive();
        if (later) world.shakePad(car.get(), 0.2f, 0.5f, 0.125f, 5);  // HD 0x65c38
        else world.shakePad(car.get(), 0.2f, 0.2f, 0.25f, 5);
        if (const world::Ref<world::Pack> made = world.makeBatch(data().harpoon)) {
            world::Births::record(pack(), *made, data().harpoon);
            const Way at = towards();
            const double lift = physics::cosine(at.lift);
            const V3 way = rotate(pack()->root().place().turn, {physics::cosine(at.turn) * lift, physics::sine(at.turn) * lift, physics::sine(at.lift)});
            physics::Pose place{softPoint(*shown_->root().body, {}), physics::along(way)};  // 0x2c9d6c
            const V3 speed = way * at.speed + (later ? pack()->root().speed() : shown_->root().speed()).linear;
            const double step = world.stepLength();
            const f32 z = speed.z * step;
            V3& p = place.position;
            p = {speed.x * step + p.x, speed.y * step + p.y, static_cast<double>(z) + p.z};
            made->setPlace(place);
            made->setSpeed({speed, {}});
            // PS2 0x281520, HD 0x65e60: start one step ahead and move again this step.
            if (later) made->activateNow();
            else made->activate();
            hear(data().shot, p);
            world.space->ignore(*made->body, *car->body, 0.25);
            if (auto* harpoon = dynamic_cast<Harpoon*>(made->find("dp_harpoon"))) harpoon->by = car, harpoon->weapon = this;
        }
        waits_ = true;
        if (--left_ >= 1) return reloadLater();
        foldAway(*pack(), 0.25, {[](world::World&, Object* self, int) {  // 0xa25c0
                                     auto& gun = *static_cast<Gun*>(self);
                                     if (!gun.packInactive && gun.pack() && gun.pack()->active) gun.pack()->detachLater(true);
                                 },
                                 this, 0});
    }

    int32_t left_ = 0;                // +1c
    bool waits_ = false;              // +20
    world::Ref<world::Pack> shown_;   // +24
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponHarpoon, rerun::funcs::GunShared, rerun::funcs::Gun);
}
