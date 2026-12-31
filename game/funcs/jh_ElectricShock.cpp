// The shock of a lightning gun of the later versions: it hangs on whom it has struck for a tenth of a second after the last time, makes them tremble, slows a car
// down at first and hurts. Addresses of the HD version, in the PS2's the same
#include "funcs/electric_shock.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/wound.h"
#include "physics/joints.h"
#include "physics/simulation.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/noise.h"
#include "world/picture.h"

namespace rerun::funcs {
namespace {

using physics::V3;

constexpr float kAny = 6.103702e-05f;  // a random number times this is 0 to 2
constexpr uint32_t kEvery = 0x3f;      // it hurts in every step whose ticks (120 in a second) have none of these bits: every 16th

struct ShockShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float damage = 0.15f;                    // +34: nobody reads it
    int32_t number = 0;                      // +38: of its kind of blow
    float scoreRate = 0;                     // +3c: nobody reads it
    float lasts = 0.5f, slows = 1;           // +40, +44
    world::Ref<world::Object> texture;       // +48
    float trembles = 0, swells = 0;          // +50, +54
    int32_t bolts = 0;                       // +58
    float width = 0;                         // +5c
    int32_t pieces = 0;                      // +60
    V3 scatter;                              // +64
    std::string cinder;                      // +70: nobody reads it
    void load(world::Fields& f) override {
        f("m1_damage", damage), f("m1_scoreId", number), f("m1_scoreRate", scoreRate), f("m1_lifeTime", lasts), f("m1_speedScale", slows);
        f("m1_boltTexture", texture), f("m1_maxJitter", trembles), f("m1_maxScaleOffset", swells), f("m1_boltCount", bolts), f("m1_boltWidth", width);
        f("m1_boltTesselation", pieces), f("m1_boltScatterR", scatter), f("m1_cinderFxPid", cinder);
        stepList = 1;
    }
    double amount() const { return number == 63 ? 0.24 : 0; }  // 0x431c04. The lethal one's (64) is 0
    int points() const { return number == 63 ? 1 : 0; }        // 0x431af4
};

class Shock final : public ElectricShock {
public:
    using ElectricShock::ElectricShock;

    void packActive(bool active) override {  // 0x188e10
        on_ = active;
        if (!active) return;
        const ShockShared& s = data();
        last_ = static_cast<float>(static_cast<double>(world.time()) - 0.0078125);
        if (whom_)
            if (Car* car = carOf(*whom_)) car->takeOver(s.lasts, 2, 0, s.slows);
        world.after(s.lasts, {check, this, 0});
        moved_ = size_ = {};
    }

    void step() override {  // 0x189070
        const ShockShared& s = data();
        if (!on_ || !whom_ || !whom_->active) return;
        if (!(world.ticks() & kEvery)) jolt(*whom_, {s.amount(), s.points(), by_.get(), weapon_.get()}, worldPoint(), 0.5);  // 0x18905c
        if (!whom_ || !whom_->active) return;
        // Every second step another way and another size, and in the ones between it is the opposite of that
        const auto any = [&] { return static_cast<double>(world.random.next()) * static_cast<double>(kAny) - 1.0; };
        const auto anywhere = [&](double most) {
            const double x = any() * most, y = any() * most;
            return V3(x, y, any() * most);
        };
        if (world.stepCount() & 1) {
            moved_ = anywhere((1.0 - (static_cast<double>(world.time()) - last_) / s.lasts) * s.trembles);
            size_ = -size_;
        } else {
            moved_ = -moved_;
            const double half = static_cast<double>(s.swells) * 0.5;
            size_ = anywhere(s.swells) - V3(half, half, half);
        }
        // A shock can attach to rigid scenery. Keep its contact points fixed
        // even when the temporary attachment takes it out of the static tree.
        auto& root = *whom_->root().body;
        if (!(root.body->flags & physics::kMayBend) && physics::jointOf(root).kind() == physics::JointKind::Rigid) return;
        physics::SoftBody& body = world.space->softBodies().force(root);
        physics::SoftPoints to = body.rest({0, physics::SoftForm::Curved});
        for (V3& p : to.at) p = {size_.x * p.x + moved_.x + p.x, size_.y * p.y + moved_.y + p.y, size_.z * p.z + moved_.z + p.z};
        body.pullTo(to, 16, 0);
    }

    void show(world::Picture& picture) const override {  // 0x1895b0
        const ShockShared& s = data();
        const auto* texture = dynamic_cast<const world::Resource*>(s.texture.get());
        if (!on_ || !texture || !whom_ || !whom_->root().body) return;
        world::SeenBolts& seen = picture.bolts.emplace_back();
        const V3 from = worldPoint();
        const physics::Pose place = worldPlace();
        seen = {&texture->data, from, from - frame->speed().linear * static_cast<double>(world.stepLength()), {}, frame->place().turn, s.scatter, s.pieces, s.width, 5.5f, 64, false};
        // Each goes to one side of the box around it, which one the clock says, and wanders there
        const physics::Box& box = boxOf(whom_->root());
        const double now = world.time();
        for (int i = 0; i < s.bolts; i++) {
            const double side = world::noise(i, 0, now) * 6.0 - 3.0;
            const int on = std::abs(static_cast<int>(side));
            V3 at = box.centre;
            for (int k = 0; k < 3; k++) {
                const double part = world::noise(i, k, now * 5.0);
                at[k] = at[k] + (k == on ? (side < 0 ? -1.0 : 1.0) * (part + 0.75) : (part * 2.0 - 1.0) * 2.0) * box.half[k];
            }
            seen.ends.push_back(point(place, at));
        }
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(on_), h.add(last_), h.add(whom_), h.add(by_), h.add(weapon_), h.add(moved_), h.add(size_);
    }

private:
    const ShockShared& data() const { return static_cast<const ShockShared&>(*shared); }

    static void check(world::World& world, Object* self, int) {  // PS2 0x2d4820
        auto& shock = *static_cast<Shock*>(self);
        if (shock.packInactive || !shock.pack()) return;
        const double since = static_cast<double>(world.time()) - shock.last_, lasts = shock.data().lasts;
        if (lasts < since) shock.pack()->detachLater(true);
        else world.after(static_cast<float>(lasts - since), {check, self, 0});
    }

    bool on_ = false;   // +14
    V3 moved_, size_;   // +24, +30
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_ElectricShock, rerun::funcs::ShockShared, rerun::funcs::Shock);
}
