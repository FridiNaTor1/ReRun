// The launcher of the seeking missiles: carries one at a time and lets it go at the target
#include "funcs/delayed_load.h"
#include "funcs/seeking_missile.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::V3;

struct MissileLauncherShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string missile;                              // +60
    int32_t startAmmo = 0;                            // +68
    V3 loadPlace;                                     // +6c
    float reload = 0, shrinkTime = 0, buzzerDelay = 0;  // +78, +7c, +80
    V3 loadRumble, fireRumble;                        // +84, +90: strong, weak, seconds
    world::Ref<world::Object> loading, buzzer;        // +9c, +a4
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_missilePid", missile), f("m1_missileCount", startAmmo), f("m1_missilePosition", loadPlace), f("m1_reloadDelay", reload);
        if (world.setup.rules.overdrive()) {
            startAmmo = 6;  // HD 0x179528 and 0x1795cc, PS2 0x2eb7a0
            reload = 1.5f;  // HD 0x1793fc, PS2 0x2eafe0
        }
        f("m1_shrinkTime", shrinkTime), f("m1_abortBuzzerDelay", buzzerDelay), f("m1_loadRumble", loadRumble), f("m1_fireRumble", fireRumble);
        f("m1_loadSound", loading), f("m1_abortSound", buzzer);
    }
};

class MissileLauncher final : public DelayedLoadWeapon {
public:
    using DelayedLoadWeapon::DelayedLoadWeapon;  // ready +1c, stock +24

    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().startAmmo)}; }

    void receive(const world::Message& message, const world::Delivery& delivery) override {
        if (message.kind == world::MessageKind::Spawned) later<&MissileLauncher::take>(0);
        // PS2 0x2eb710. Detaching the missile can change the launcher's running state.
        if (world.setup.rules.overdrive() && message.kind == world::MessageKind::SetSwitch &&
            static_cast<const world::SetSwitch&>(message).value == 1)
            shoot();
        Func::receive(message, delivery);
    }

    void runs(bool on) override {
        if (on && !world.setup.rules.overdrive()) shoot();
        Weapon::runs(on);
    }

    void state(world::StateHash& h) const override {
        DelayedLoadWeapon::state(h);
        h.add(ready_), h.add(since_), h.add(left_), h.add(silentUntil_), h.add(missile_);
    }

private:
    using Shared = MissileLauncherShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    template <void (MissileLauncher::*what)()>
    static void call(world::World&, world::Object* self, int) {
        (static_cast<MissileLauncher*>(self)->*what)();
    }
    template <void (MissileLauncher::*what)()>
    void later(float seconds) {
        world.after(seconds, {&call<what>, this, 0});
    }

    void play(const world::Ref<world::Object>& which, const V3& from) const {
        if (const auto* sound = dynamic_cast<const world::Resource*>(which.get())) world.hear(*this, {&sound->data, from, {}});
    }

    void take() {  // 0xe5300
        if (packInactive) return;
        ready_ = true;
        since_ = world.time();
        loadNext();
        growOut(data().shrinkTime);
        pack()->hidden = false;
        loadAmmo(data().startAmmo);
    }

    void loadNext() {  // 0xe50d0
        if (packInactive) return;
        const Shared& s = data();
        const physics::Pose seat{s.loadPlace, {}};
        const world::Ref<world::Pack> made = throwBatch(world, s.missile, softPose(*frame->body, seat), worldSpeed());
        if (made) {
            world::Births::record(pack(), *made, s.missile);
            made->sendSpawned(frame.get(), this);
        }
        missile_ = made.get();
        if (!made) return;
        made->standAside(true);
        made->attachLater(*frame, seat);
        play(s.loading, worldPoint());
        world.shakePad(pack()->rootPack(), s.loadRumble.x.value(), s.loadRumble.y.value(), s.loadRumble.z.value(), 4);
    }

    void shoot() {  // 0xe5570
        const Shared& s = data();
        if (!ready_ || static_cast<double>(world.time()) - since_ < s.shrinkTime || left_ <= 0) return;
        if (!missile_ || !missile_->active) {
            const world::Camera* camera = world.cameraOf(pack()->holder());
            if (camera && silentUntil_ <= world.time()) play(s.buzzer, camera->place.position);
            return;
        }
        auto* missile = dynamic_cast<SeekingMissile*>(missile_->find("jh_SeekingMissile", false));
        if (!missile || !missile->waiting()) {
            play(s.buzzer, worldPoint());
            return;
        }
        left_--;
        if (world.setup.rules.overdrive()) {  // PS2 0x2eafe0
            missile_->standAside(false);
            missile_->detach(false);
            if (const auto* on = pack()->holder()) world.space->ignore(*missile_->body, *on->body, 2);
        } else {
            missile_->detachLater(false);
            if (const auto* on = pack()->holder()) world.space->ignore(*missile_->body, *on->body, 5);
            missile_->standAside(false);
        }
        missile->aimAt(target());
        missile->fire();
        world.shakePad(pack()->rootPack(), s.fireRumble.x.value(), s.fireRumble.y.value(), s.fireRumble.z.value(), 6);
        missile_ = nullptr;
        if (left_ < 1) {
            empty();
        } else {
            silentUntil_ = static_cast<float>(static_cast<double>(world.time()) + s.buzzerDelay);
            later<&MissileLauncher::loadNext>(s.reload);
        }
    }

    void empty() {  // 0xe5490
        ready_ = false;
        shrink({0, 0, 0}, data().shrinkTime);
        world.forget(this, &call<&MissileLauncher::loadNext>);
        later<&MissileLauncher::thrownAway>(data().shrinkTime);
    }
    void thrownAway() {  // 0xe5400
        if (packInactive) return;
        world.forget(this, &call<&MissileLauncher::loadNext>);
        pack()->detachLater(true);
    }

    float since_ = 0;                   // +20
    float silentUntil_ = 0;             // +28; what the memory held before the first shot in the original
    world::Weak<world::Pack> missile_;  // +2c
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_MissileLauncher, rerun::funcs::MissileLauncherShared, rerun::funcs::MissileLauncher);
}
