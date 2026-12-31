// The freeze ray: a flash to whatever its body touches, or straight ahead. Who has a driver, or stands loose and can break, gets a block of ice.
#include <limits>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/ice_cube.h"
#include "funcs/marks.h"
#include "funcs/moves.h"
#include "funcs/pull.h"
#include "funcs/ray.h"
#include "funcs/switches.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

constexpr float kReach = 12;  // 0x27c950

struct FreezeShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string cube;                                      // +60
    int32_t uses = 5;                                      // +68
    float activeTime = 2, freezeTime = 5, meltTime = 0.5;  // +6c, +70, +74
    world::Ref<world::Object> freezes, on, off, misfires;  // +78, +80, +88, +90
    world::Ref<world::Object> texture;                     // +98

    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1IceCube", cube), f("m1MaxUses", uses), f("m1ActiveTime", activeTime), f("m1FreezeTime", freezeTime), f("m1MeltTime", meltTime);
        f("m1FreezeSound", freezes), f("m1TurnOnSound", on), f("m1TurnOffSound", off), f("m1CannotFireSound", misfires), f("rayTexture", texture);
    }
};

class FreezeRay final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(capacity())}; }
    int killLine() override { return 0x100; }  // 0xa3470

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xa5d10
        if (message.kind == world::MessageKind::SetSwitch && static_cast<const world::SetSwitch&>(message).value == 1) {
            if (shines_) {
                if (pack()->player) hear(data().misfires, worldPoint());
            } else if (until_ < world.time()) {
                until_ = static_cast<float>(static_cast<double>(world.time()) + (later() ? 0.5 : data().activeTime));  // PS2 0x280440, HD 0x627b8
                shines_ = true;
                hear(data().on, worldPoint());
                switchSlot(*pack(), 9, true);
                pack()->standAside(false);
            }
        } else if (message.kind == world::MessageKind::Spawned) {  // 0xa35f0
            pack()->standAside(true);
            left_ = capacity();
            until_ = static_cast<float>(world.time() + 0.25);
            comeOut(*pack());
        } else if (message.kind == world::MessageKind::Damage) {
            const int state = static_cast<const world::Damage&>(message).newState;
            if (state == 4 || state == 2) until_ = static_cast<float>(world.time() - 1.0);
        }
        Weapon::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        if (contact.otherShape->byte(0x0f) & 0x11) return physics::Answer::Ignore;
        if (metAt_ != world.time()) meets_.clear();
        world::Pack& whom = *contact.other->owner->pack->rootPack();
        if (later()) {
            // Whatever has no shield and is not as big as a house (PS2 0x17c360: the mean of its three halves), trees and signs too
            if (world.inhibitDamage || shielded(whom)) return physics::Answer::Stop;
            const V3& half = boxOf(whom.root()).half;
            if ((half.x + half.y + half.z) * 0.33333334f >= 5.0) return physics::Answer::Stop;
        } else if (!whom.driven &&
                   !(whom.kind() == 5 && whom.shared->brittle && physics::jointOf(*whom.root().body).kind() == physics::JointKind::Free))
            return physics::Answer::Stop;
        meets_.push_back({whom.root().place().position, contact.normal * 2.0});
        metAt_ = world.time();
        if (!world::marked<world::IsFrozen>(whom.notes) && (later() ? !whom.doubleDamage : !world::marked<world::CanTunnel>(whom.notes))) freeze(whom);
        return physics::Answer::Stop;
    }

    void step() override {  // 0xa5260
        if (!shines_) return meets_.clear();
        world.shakePad(pack(), 0, 0.5f, 0.125f, 5);
        physics::Axes axes{{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}}};
        if (metAt_ == world.time()) {
            if (!meets_.empty()) {
                axes[0] = pointBack(frame->place(), meets_.front().at);
                axes[2] = {0, 0, 1};
                straighten(axes, 0, 2);
            }
        } else {
            meets_.clear();
            const physics::Pose place = worldPlace();
            physics::Ray ray;
            ray.from = place.position, ray.along = axisX(place.turn), ray.length = kReach;
            ray.meets[2] = false;
            physics::RayHit hit;
            if (world.space->ray(ray, hit)) {
                meets_.push_back({hit.point, hit.normal});
            } else {
                const V3& way = ray.along;
                const f32 y = way.y * static_cast<double>(kReach), z = way.z * static_cast<double>(kReach);
                meets_.push_back({{way.x * static_cast<double>(kReach) + ray.from.x, static_cast<double>(y) + ray.from.y, static_cast<double>(z) + ray.from.z}, {}});
            }
        }
        physics::SoftBody& body = world.space->softBodies().force(*frame->body);
        wag(world, body, axes);
        if (!(until_ < world.time())) return;
        shines_ = false;
        if (body.priority <= 4) body.priority = 4, body.setSpring(8, 1);
        hear(data().off, worldPoint());
        switchSlot(*pack(), 9, false);
        pack()->standAside(true);
        if (--left_ > 0) {
            until_ = static_cast<float>(static_cast<double>(world.time()) + common().between);
            return;
        }
        until_ = std::numeric_limits<float>::max();
        body.pullTo(body.points(), 8, 1);
        foldAway(*pack(), 0.5, {[](world::World&, Object* self, int) {  // 0xa3430
                                    auto& ray = *static_cast<FreezeRay*>(self);
                                    if (!ray.packInactive && ray.pack() && ray.pack()->active) ray.pack()->detachLater(true);
                                },
                                this, 0});
    }

    void show(world::Picture& picture) const override {  // 0xa3bf0
        const auto* texture = dynamic_cast<const world::Resource*>(data().texture.get());
        if (!texture || meets_.empty()) return;
        world::SeenFlash& flash = picture.flashes.emplace_back();
        const V3 from = worldPoint(), moved = frame->speed().linear * static_cast<double>(world.stepLength());
        flash = {pack()->id, &texture->data, from, from - moved, {}};
        for (const Meeting& m : meets_) flash.meets.push_back({m.at, m.normal});
    }

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(shines_), h.add(until_), h.add(left_), h.add(metAt_);
        for (const Meeting& m : meets_) h.add(m.at), h.add(m.normal);
    }

private:
    const FreezeShared& data() const { return static_cast<const FreezeShared&>(*shared); }
    bool later() const { return world.setup.rules.overdrive(); }
    int32_t capacity() const { return later() ? 8 : data().uses; }  // PS2 0x280440, HD 0x61ae8: whatever the file says
    struct Meeting {
        V3 at, normal;  // nothing met: no normal
    };

    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
    }

    // 0xa5720: what the meshes of a pack and of all that hangs on it take, seen from the pack
    static physics::Box sizeWithAll(world::Pack& whom) {
        physics::Box box;
        if (!whom.active) return box;
        const physics::Pose from = whom.root().place();
        V3 least{1e19f, 1e19f, 1e19f}, most{-1e19f, -1e19f, -1e19f};
        std::vector<world::Pack*> all;
        whom.allPacks(all);
        for (const world::Pack* one : all) {
            if (const auto* counts = one->notes.find<world::CountsForSize>(); counts && !counts->on) continue;
            if (!one->shared->data.mesh) continue;
            for (const pita::Vertex& v : one->shared->data.mesh->vertices) {
                const V3 p = pointBack(from, softPoint(*one->frames[v.frame]->body, v.position));
                for (int i = 0; i < 3; i++) {
                    if (p[i] < least[i]) least[i] = p[i];
                    if (most[i] < p[i]) most[i] = p[i];
                }
            }
        }
        for (int i = 0; i < 3; i++) box.centre[i] = (static_cast<double>(most[i]) + least[i]) * 0.5, box.half[i] = (static_cast<double>(most[i]) - least[i]) * 0.5;
        return box;
    }

    void freeze(world::Pack& whom) {  // 0xa5990
        if (!whom.shallBeActive) return;
        const FreezeShared& w = data();
        const world::Ref<world::Pack> made = world.makeBatch(w.cube);
        if (!made) return;
        const physics::Box around = sizeWithAll(whom);
        if (!(around.half.x >= 0)) return;  // nothing of it is to be seen: HD's runner without a driver. The ice would have no end
        if (auto* cube = dynamic_cast<IceCube*>(made->find("dp_IceCube"))) {
            cube->lasts = static_cast<float>((whom.player ? 1.0 : 1.75) * w.freezeTime);
            cube->melts = w.meltTime;
            cube->around = around;
            cube->holds = &whom;
        }
        made->attachLater(whom.root(), {around.centre, {}});
        made->notes.get<world::CountsForSize>().on = false;
        using physics::CarControl;
        if (Car* car = carOf(whom)) car->takeOver(later() ? w.freezeTime : static_cast<double>(w.meltTime) + w.freezeTime, 2, 0x9f);  // PS2 0x27e910
        whom.notes.get<world::IsFrozen>().on = true;
        whom.notes.get<world::CannotPickUp>().on = true;
        whom.notes.get<world::CannotPickUpFlags>().on = true;
        whom.setDamage(4, pack()->rootPack(), this, later() ? 4 : 5);  // HD 0x62604
        whom.notes.get<world::DriverCues>().bits |= world::DriverCues::kThreatened;
        hear(w.freezes, whom.root().place().position);
    }

    bool shines_ = false;          // +1c
    float until_ = 0;              // +20: it shines, or is not ready again
    int32_t left_ = 0;             // +24
    float metAt_ = 0;              // +28
    std::vector<Meeting> meets_;   // +2c
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponFreezeRay, rerun::funcs::FreezeShared, rerun::funcs::FreezeRay);
}
