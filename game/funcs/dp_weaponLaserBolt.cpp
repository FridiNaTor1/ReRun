// A shot of the laser: sparks off everything, once each; a car that has been hit often enough in a short time catches fire
#include <algorithm>
#include <cmath>

#include "funcs/chance.h"
#include "funcs/cinder.h"
#include "funcs/laser_bolt.h"
#include "funcs/marks.h"
#include "funcs/sprite.h"
#include "funcs/slice.h"
#include "funcs/whose.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::V3;

struct BoltShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t hits = 1;                                                // +34: that many set a car on fire
    float within = 0;                                                // +38: seconds for all of them
    int32_t ricochets = 0;                                           // +3c
    std::string cinder, sparks;                                      // +40, +48
    world::Ref<world::Object> onCar;                                 // +50
    std::array<world::Ref<world::Object>, 3> onThing, offThing;      // +58, +70
    void load(world::Fields& f) override {
        f("m1_maxHits", hits), f("m1_totalTime", within), f("m1_ricochetRate", ricochets);
        f("m1_cinderFXPack", cinder), f("m1_laserFXPack", sparks), f("m1_hitCarSound", onCar);
        f("m1_hitSound00", onThing[0]), f("m1_hitSound01", onThing[1]), f("m1_hitSound02", onThing[2]);
        f("m1_ricochetSound00", offThing[0]), f("m1_ricochetSound01", offThing[1]), f("m1_ricochetSound02", offThing[2]);
    }
};

class Bolt final : public LaserBolt, public Owned {
public:
    using LaserBolt::LaserBolt;
    world::Pack* whose() const override { return by.get(); }

    void packActive(bool active) override {  // 0xa1270
        if (!active) by = nullptr, weapon = nullptr;
    }
    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xa12b0
        if (message.kind == world::MessageKind::Spawned) pack()->rootPack()->notes.get<world::CanSink>().on = true;
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        if (contact.otherShape->byte(0x0f) & 0x11) return physics::Answer::Ignore;
        const world::Delivery there = deliveryOf(contact);
        const world::Ref<world::Pack> hit = there.from->pack->rootPack();
        if (std::any_of(met_.begin(), met_.end(), [&](const auto& one) { return one.get() == hit.get(); })) return physics::Answer::Go;
        met_.push_back(hit.get());
        const BoltShared& s = data();
        const V3 at = there.place.position;

        physics::Axes axes;
        axes[2] = contact.normal;
        physics::axesAboutZ(axes);
        std::array<V3, 12> speeds;
        for (V3& speed : speeds) {
            V3 v;
            v.x = aside(world.random) * 8.0;
            v.y = aside(world.random) * 8.0;
            v.z = world.random.next() * static_cast<double>(0.000244148076f);  // 0x27c888
            speed = fromAxes(axes, v);
        }
        burst(world, s.sparks, at, inFlight(world, speeds));

        if (!hit->driven && !world::marked<world::CanBurn>(hit->notes)) {
            for (world::Pack* one = there.from->pack.get(); one; one = one->holder())
                if (one->shared->brittle) {
                    one->hurt(one->root(), 0.5f, by.get(), weapon.get(), at, contact.normal);
                    break;
                }
            const auto dull = std::nearbyint(world.random.next() * static_cast<double>(s.ricochets) * static_cast<double>(3.051851e-05f));
            const auto which = static_cast<size_t>(std::nearbyint(world.random.next() * static_cast<double>(9.15555283e-05f)));  // 0x27c884
            if (which < 3) hear(dull < 1 ? s.offThing[which] : s.onThing[which]);
            return physics::Answer::Go;
        }
        hear(s.onCar);
        if (world.setup.rules.overdrive()) {  // HD 0x67e94, PS2 0x282d10
            const auto burn = [&] {
                const auto fire = world.makeBatch(s.cinder.empty() ? "dpCinder" : s.cinder);
                if (!fire) return false;
                const auto wreck = wreckBody(*hit);
                if (!wreck) return false;
                wreckEvent(*hit, by.get());
                wreck->notes.get<world::CanBurn>().on = true;
                ignite(*wreck, *fire, nullptr, nullptr, pointBack(wreck->root().place(), at), false, 0);
                return true;
            };
            if (by.get() != hit.get()) jolt(*hit, {0.16, 1, by.get(), weapon.get(), false, false, there.place}, at, 0, burn);
            return physics::Answer::Go;
        }
        world.shakePad(hit.get(), 0.5f, 0.75f, 0.25f, 8);
        if (by.get() != hit.get() && enough(*hit) && !world::marked<world::IsBurning>(hit->notes)) {
            hit->notes.remove<world::LaserHits>();
            if (const world::Ref<world::Pack> cinder = world.makeBatch(s.cinder))
                ignite(*hit, *cinder, by.get(), weapon.get(), pointBack(hit->root().place(), at), false, 2);
        }
        hit->shock(0.25f, by.get(), weapon.get(), 2);
        return physics::Answer::Go;
    }

    void drop() override { by = nullptr, weapon = nullptr, Func::drop(); }
    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(by), h.add(weapon);
        for (const auto& one : met_) h.add(one);
    }

private:
    const BoltShared& data() const { return static_cast<const BoltShared&>(*shared); }
    void hear(const world::Ref<world::Object>& sound) {
        if (const auto* one = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }
    bool enough(world::Pack& hit) const {  // 0xa1040
        if (hit.kind() == 5) return true;
        auto& note = hit.notes.get<world::LaserHits>();
        const BoltShared& s = data();
        if (static_cast<double>(s.within) / s.hits < static_cast<double>(world.time()) - note.last) note.hits = 0;
        note.hits++;
        note.last = world.time();
        return s.hits <= note.hits;
    }

    std::vector<world::Weak<world::Pack>> met_;  // +1c
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponLaserBolt, rerun::funcs::BoltShared, rerun::funcs::Bolt);
}
