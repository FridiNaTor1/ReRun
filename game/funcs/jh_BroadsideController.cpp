// The broadside: two cannons on each side of a car, all of which shoot at once at who drives beside it
#include <algorithm>
#include <cmath>

#include "funcs/delayed_load.h"
#include "funcs/broadside_cannon.h"
#include "funcs/mount.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct BroadsideShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string cannon;                     // +60
    int32_t startAmmo = 0;                  // +68
    float reload = 0, buzzerDelay = 0;      // +6c, +70
    world::Ref<world::Object> buzzer;       // +74
    float apart = 0;                        // +7c: half of the way between the two on one side
    float offset = 0;                       // +80: never read
    int32_t aimSignal = 0;                  // +84
    float radius = 0;                       // +88: for the computer: how far before or behind its middle
    float mostAngle = 0;                    // +8c: radians
    V3 rumble;                              // +90: strong, weak, seconds
    world::MessageList shot;                // +9c
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_cannonPid", cannon), f("m1_startAmmo", startAmmo), f("m1_reloadTime", reload), f("m1_buzzerDelay", buzzerDelay), f("m1_buzzerSound", buzzer);
        f("m1_cannonSeparation", apart), f("m1_cannonFireTimeOffset", offset), f("m1_aimSignalId", aimSignal), f("m1_targetCylinderRadius", radius);
        f("m1_maxAimAngle", mostAngle), f("m1_fireRumble", rumble), f("m1_fireMsgs", shot);
        if (world.setup.rules.overdrive()) {
            startAmmo = 16;  // HD 0x15c8c4, PS2 0x2dab60
            between = 2, farthest = 20;
        }
    }
};

class Broadside final : public DelayedLoadWeapon {
public:
    using DelayedLoadWeapon::DelayedLoadWeapon;  // ready +1c, stock +20

    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().startAmmo)}; }  // 0xe9df0
    int killLine() override { return 0xe4; }                                                                               // 0xe9ef0

    double score(world::Pack* target, float wish, float reach) override {  // 0xe9f70
        if (!ready_ || !target) return -1;
        const V3 at = pointBack(worldPlace(), target->middle());
        if (static_cast<double>(reach) * radius2_ < at.x * at.x + at.z * at.z) return -1;
        if (static_cast<double>(reach) * data().farthest < std::abs(static_cast<double>(at.y))) return -1;
        return at.y * at.y + static_cast<double>(wish) * 256.0;
    }

    void packActive(bool active) override {  // 0xeada0
        if (active) {
            world.after(0, {&take, this, 0});
        } else {  // 0xead40
            ready_ = false;
            cannons_.clear();
            world.forget(this, &gone);
        }
        DelayedLoadWeapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xea600
        if (message.kind == world::MessageKind::SetSwitch) {
            if (!ready_) return;
            if (static_cast<const world::SetSwitch&>(message).value == 1) shoot();
        }
        Func::receive(message, delivery);
    }

    void step() override;

    // The cannons know their controller too: two that only know one another would keep each other's memory
    void drop() override { cannons_.clear(), Weapon::drop(); }

    void state(world::StateHash& h) const override {
        DelayedLoadWeapon::state(h);
        h.add(ready_), h.add(left_), h.add(since_), h.add(radius2_);
        for (const auto& cannon : cannons_) h.add(cannon);
    }

private:
    using Shared = BroadsideShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    static void take(world::World& world, Object* object, int);
    static void gone(world::World&, Object* object, int) {  // 0xe9ed0
        if (auto* self = static_cast<Broadside*>(object); !self->packInactive) self->pack()->detachLater(true);
    }

    void shoot() {  // 0xea4f0
        if (left_ <= 0) return;
        const Shared& s = data();
        const double since = static_cast<double>(world.time()) - since_;
        if (since < s.reload) {
            const auto* sound = dynamic_cast<const world::Resource*>(s.buzzer.get());
            if (sound && since > s.buzzerDelay) world.hear(*this, {&sound->data, worldPoint(), {}});
            return;
        }
        // The time of the last shot stays that of the first: once out they shoot as often as the trigger is pulled
        for (const auto& cannon : cannons_)
            if (cannon) cannon->fire();
        world.send(static_cast<Shared&>(*shared).shot, this, frame.get());
        world.shakePad(pack()->rootPack(), s.rumble.x.value(), s.rumble.y.value(), s.rumble.z.value(), 6);
        if (--left_ < 1) empty();
    }

    void empty() {  // 0xea1c0
        ready_ = false;
        if (cannons_.empty() || !cannons_.front()) return;
        const auto seconds = static_cast<float>(cannons_.front()->seconds());
        for (const auto& cannon : cannons_)
            if (cannon) cannon->close();
        world.after(seconds, {&gone, this, 0});
    }

    float since_ = 0;                                    // +24
    std::vector<world::Weak<BroadsideCannon>> cannons_;  // +28: two on the left, two on the right
    float radius2_ = 0;                                  // +2c
};

void Broadside::take(world::World& world, Object* object, int) {  // 0xea8d0
    auto* self = static_cast<Broadside*>(object);
    world::Pack* const car = self->packInactive ? nullptr : self->pack()->holder();
    if (!car) return;
    const Shared& s = self->data();
    self->loadAmmo(s.startAmmo);
    self->radius2_ = static_cast<float>(static_cast<double>(s.radius) * s.radius);
    self->ready_ = true;
    std::array<physics::Pose, 2> sides{car->root().place(), car->root().place()};
    for (const world::Ref<world::Func>& func : car->funcs)
        if (const auto* mount = dynamic_cast<const Mount*>(func.get()))
            if (const uint8_t place = mount->data().place; place == 5 || place == 6) sides[place - 5u] = mount->worldPlace();
    for (size_t i = 0; i < 4; i++) {
        physics::Pose& at = sides[i / 2];
        if (i % 2 == 0) {
            turnAbout(at.turn, 2, i == 0 ? 1.5707964f : -1.5707964f);
            const V3 way = axisY(at.turn);
            const double y = static_cast<double>(way.y) * s.apart, z = static_cast<double>(way.z) * s.apart;
            at.position = {static_cast<double>(way.x) * s.apart + at.position.x, y + at.position.y, z + at.position.z};
        } else {
            const V3 way = axisY(at.turn);
            const f32 x = static_cast<double>(way.x) + way.x, z = (static_cast<double>(way.z) + way.z) * s.apart;
            const double y = (static_cast<double>(way.y) + way.y) * s.apart;
            at.position = {at.position.x - x * static_cast<double>(s.apart), at.position.y - y, static_cast<double>(at.position.z) - z};
        }
        const world::Ref<world::Pack> made = throwBatch(world, s.cannon, at, {});
        if (!made) return;  // the original would stop there for good
        made->sendSpawned(self->frame.get(), self);
        self->cannons_.push_back(dynamic_cast<BroadsideCannon*>(made->find("jh_BroadsideCannon", false)));
        world::Frame& on = car->root();
        made->attachLater(on, {pointBack(on.place(), at.position), turnFromTo(on.place().turn, at.turn)});
    }
    // As if the last shot had been so long ago that the next one may come when they are out
    if (self->cannons_.back()) self->since_ = static_cast<float>(self->cannons_.back()->seconds() + world.time() - s.reload);
}

void Broadside::step() {  // 0xea240
    if (!ready_ || cannons_.size() < 4) return;
    const Shared& s = data();
    const float most = s.mostAngle, least = -most;
    const auto within = [&](double angle) {
        const double below = angle < most ? angle : most;
        return static_cast<float>(below > least ? below : least);
    };
    // Level when the car leans
    const f32 lean = std::clamp(axisY(worldPlace().turn).z.value(), -1.0f, 1.0f);
    const double x = lean;
    const float level = within(-physics::arcTangent(x, std::sqrt((1.0 - x) * (x + 1.0))));
    std::array<float, 4> angles{level, level, -level, -level};
    if (const world::Pack* at = target()) {
        const V3 middle = at->middle();
        const size_t side = pointBack(worldPlace(), middle).y > 0 ? 0 : 2;
        if (cannons_[side] && cannons_[side + 1]) {
            const physics::Pose &one = cannons_[side]->pack()->root().place(), &other = cannons_[side + 1]->pack()->root().place();
            const f32 y = static_cast<double>(one.position.y) + other.position.y, z = static_cast<double>(one.position.z) + other.position.z;
            const physics::Pose between{{(static_cast<double>(other.position.x) + one.position.x) * 0.5, y * 0.5, z * 0.5}, one.turn};
            const V3 way = pointBack(between, middle);
            angles[side] = angles[side + 1] = within(physics::arcTangent(way.z, way.x));
        }
    }
    for (size_t i = 0; i < 4; i++)
        if (cannons_[i]) cannons_[i]->pack()->setSignal(s.aimSignal >= 0 && s.aimSignal <= 3 ? s.aimSignal + 1 : 0, angles[i]);
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_BroadsideController, rerun::funcs::BroadsideShared, rerun::funcs::Broadside);
}
