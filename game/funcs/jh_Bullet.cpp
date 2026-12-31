// A bullet: leaves a hole, whistles off the ground, hits a car, which gives way for a moment and falls apart after enough hits by anybody
#include <cmath>

#include "funcs/bullet_hole.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/points.h"
#include "funcs/whose.h"
#include "funcs/wound.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::V3;

struct BulletHit {
    float amount;
    int points, impulse;
};

constexpr BulletHit shotFor(int scoreId) {
    switch (scoreId) {
        case 7: return {0.48f, 4, 4};
        case 8:
        case 32: return {0.24f, 1, 2};
        case 21: return {0.12f, 0, 1};
        default: return {};
    }
}

// 0x29b74c: the last hits on cars, by all bullets of the world
struct CarHits final : world::Note {
    struct Hit {
        world::Weak<world::Pack> car;
        float when;
    };
    std::vector<Hit> hits;
    void state(world::StateHash& h) const override {
        h.add(static_cast<uint32_t>(hits.size()));
        for (const Hit& hit : hits) h.add(hit.car), h.add(hit.when);
    }
};

struct BulletShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float damage = 0;                              // +34
    int32_t hitScore = 0, killScore = 0;           // +38, +3c
    std::string hole, holeInCar;                   // +40, +48
    float holeChance = 0, holeLife = 0;            // +50, +54
    int32_t hits = 0;                              // +58: that many end a car
    float forgotten = 0;                           // +5c: seconds for which a hit counts
    float carOff = 0;                              // +60
    float ricochet = 0;                            // +64: chance
    bool ends = false;                             // +68
    float noise = 0;                               // +6c: degrees
    std::array<world::Ref<world::Object>, 3> offGround;  // +70 to +80
    std::array<world::Ref<world::Object>, 4> onCar;      // +88 to +a0
    world::MessageList hitCar, hitGround, destroyedCar;  // +a8, +b0, +b8

    void load(world::Fields& f) override {
        f("m1_damage", damage), f("m1_hitScoreId", hitScore), f("m1_killScoreId", killScore);
        f("m1_bulletHole", hole), f("m1_bulletHoleCar", holeInCar);
        f("m1_bulletHoleChance", holeChance), f("m1_bulletHoleLife", holeLife);
        f("m1_maxHits", hits), f("m1_hitDecayRate", forgotten), f("m1_disableCarTime", carOff);
        f("m1_ricochetChance", ricochet), f("m1_dieOnImpact", ends), f("m1_angularNoise", noise);
        f("m1_ricochetSound00", offGround[0]), f("m1_ricochetSound01", offGround[1]), f("m1_ricochetSound02", offGround[2]);
        f("m1_hitCarSound00", onCar[0]), f("m1_hitCarSound01", onCar[1]), f("m1_hitCarSound02", onCar[2]), f("m1_hitCarSound03", onCar[3]);
        f("m1_hitCarMessages", hitCar), f("m1_hitGroundMessages", hitGround), f("m1_destroyCarMessages", destroyedCar);
    }
};

class Bullet final : public world::Func, public Owned {
public:
    using Func::Func;
    world::Pack* whose() const override { return shooter_.get(); }

    void load(world::Fields& f) override {
        f("m0_hitCarMessages", hitCar_), f("m0_hitGroundMessages", hitGround_), f("m0_destroyCarMessages", destroyedCar_);
    }
    void drop() override {
        hitCar_.clear(), hitGround_.clear(), destroyedCar_.clear();
        shooter_ = nullptr, weapon_ = nullptr;
        Func::drop();
    }
    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(spent_), h.add(shooter_), h.add(weapon_);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xeeea0
        if (message.kind == world::MessageKind::Spawned) {
            shooter_ = delivery.from ? delivery.from->pack->rootPack() : nullptr;
            weapon_ = dynamic_cast<world::Func*>(delivery.sender);
            spent_ = false;
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (spent_) return physics::Answer::Stop;
        const Shared& s = data();
        const world::Delivery there = deliveryOf(c);
        world::Pack& hit = *there.from->pack;
        const physics::Pose at = hole(hit, there);
        world::Pack* car = hit.kind() == 6 ? &hit : hit.rootPack();
        if (world.setup.rules.overdrive()) {
            // PS2 0x18c5b0 stops at the first driven pack on the way up.
            car = &hit;
            while (!car->driven && car->holder()) car = car->holder();
            strike(*car, c, at);
        } else if (car->kind() == 6) {
            hitCar(*car);
            say(s.onCar, part(4));
        } else {
            if (hit.shared->brittle) hit.hurt(hit.root(), s.damage, shooter_.get(), weapon_.get(), there.place.position, c.normal);
            if (funcs::part(world.random) < s.ricochet) say(s.offGround, part(3));
            hitGround(at);
        }
        if (s.ends) {
            spent_ = true;
            world.after(0, {[](world::World&, Object* self, int) {  // 0xee370
                                world::Pack* own = static_cast<Bullet*>(self)->pack();
                                if (!static_cast<Bullet*>(self)->packInactive && own->active && own->shallBeActive) own->setDamage(5);
                            },
                            this, 0});
        }
        return world.setup.rules.overdrive() ? physics::Answer::Stop : physics::Answer::Go;
    }

private:
    using Shared = BulletShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    // 0 to `most`, the ends half as often as the others
    size_t part(int most) {
        const float each = most == 4 ? 0.000122074038f : 9.15555283e-05f;
        return static_cast<size_t>(std::nearbyint(world.random.next() * static_cast<double>(each)));
    }
    template <size_t N>
    void say(const std::array<world::Ref<Object>, N>& sounds, size_t which) {  // one of them, or none
        if (which >= N) return;
        if (const auto* sound = dynamic_cast<const world::Resource*>(sounds[which].get())) world.hear(*this, {&sound->data, worldPoint(), {}});
    }

    // Where the messages of a hit come from: from its hole, if it leaves one
    physics::Pose hole(const world::Pack& hit, const world::Delivery& there) {
        const Shared& s = data();
        const bool car = hit.kind() == 6;
        if (!car && !(funcs::part(world.random) < s.holeChance)) return there.place;
        auto* finder = dynamic_cast<BulletHole*>(pack()->find("dp_BulletHole", false));
        const auto place = finder ? finder->holeAt(*there.from, there.place.position, worldSpeed().linear) : std::nullopt;
        if (!place) return there.place;
        const physics::Pose at = multiply(place->frame->place(), place->at);
        if (const world::Ref<world::Pack> made = world.makeBatch(car ? s.holeInCar : s.hole)) {
            made->setPlace(at);
            made->activate();
            made->attachLater(*place->frame, place->at);
            world.after(s.holeLife, {[](world::World&, Object* it, int) {  // 0xee130
                                         if (auto* one = static_cast<world::Pack*>(it); one->shallBeActive) one->detachLater(true);
                                     },
                                     made.get(), 0});
        }
        return at;
    }

    // HD 0x184ed4–0x184fc0, PS2 0x2d2400. The same score ID picks all three values.
    void strike(world::Pack& target, const physics::Contact& contact, const physics::Pose& at) {
        const Shared& s = data();
        // The original broadside has just a kill ID. Later packs put it in the hit slot.
        const BulletHit shot = shotFor(s.hitScore ? s.hitScore : s.killScore);
        const world::Ref<world::Pack> keep = &target;
        const world::Delivery there{at, {}, frame.get(), this};
        if (target.driven) {
            world.send(lists().hitCar, this, frame.get(), &there);
            world.send(hitCar_, this, frame.get(), &there);
            say(s.onCar, part(4));
        } else {
            hitGround(at);
            if (funcs::part(world.random) < s.ricochet) say(s.offGround, part(3));
        }

        physics::Frame& body = *target.root().body;
        if (!physics::isFixed(body)) {
            V3 arm = contact.middle - body.pose.position;
            physics::shortenArm(body, arm);
            arm = arm * 0.5;
            const double mass = 1.0 / (physics::yieldAt(body, contact.normal, arm) + 0.0078125);
            const V3 force = contact.normal * (-mass * physics::kStepRate * 16 * shot.impulse);
            world.space->push(body, {force, cross(arm, force)});
        }
        if (!target.driven && !target.shared->brittle) return;
        if (!wound(target, {shot.amount, shot.points, shooter_.get(), weapon_.get()}, [&] { return scatter(target); })) {
            world.send(lists().destroyedCar, this, frame.get(), &there);
            world.send(destroyedCar_, this, frame.get(), &there);
        }
    }

    // 0xeeab0
    void hitCar(world::Pack& car) {
        const Shared& s = data();
        std::vector<CarHits::Hit>& hits = world.notes.get<CarHits>().hits;
        int count = 1;
        for (size_t i = hits.size(); i-- > 0;) {
            const world::Pack* one = hits[i].car.get();
            if (!one || !one->active || static_cast<double>(world.time()) - hits[i].when > s.forgotten) hits.erase(hits.begin() + static_cast<std::ptrdiff_t>(i));
            else count += one == &car;
        }
        car.setDamage(1, shooter_.get(), weapon_.get(), pointsFor(s.hitScore));
        car.setDamage(0, shooter_.get(), weapon_.get(), 0);
        const world::Delivery there{car.root().place(), car.root().speed(), frame.get(), this};
        if (count < s.hits) {
            hits.push_back({&car, world.time()});
            world.send(lists().hitCar, this, frame.get(), &there);
            world.send(hitCar_, this, frame.get(), &there);
            if (auto* own = dynamic_cast<Car*>(car.find("rtf_car", false))) own->takeOver(s.carOff, 2, 0x2d);
            return;
        }
        std::erase_if(hits, [&](const CarHits::Hit& hit) { return hit.car.get() == &car; });
        world.send(lists().destroyedCar, this, frame.get(), &there);
        world.send(destroyedCar_, this, frame.get(), &there);
        scatter(car);
        car.setDamage(5, shooter_.get(), weapon_.get(), pointsFor(s.killScore));
    }

    bool scatter(world::Pack& car) {
        auto* custom = dynamic_cast<CustomCar*>(car.find("dp_CustomCar", false));
        if (!custom) return false;
        V3 way = frame->speed().linear;
        normalize(way);
        custom->crushed({way.x * 40.0, way.y * 40.0, way.z * 40.0});
        return true;
    }

    void hitGround(const physics::Pose& at) {
        world::Delivery there{at, {}, frame.get(), this};
        for (int axis = 0; axis < 2; axis++)
            turnAbout(there.place.turn, axis, physics::f32(aside(world.random) * (data().noise * static_cast<double>(0.0174532924f))));
        world.send(lists().hitGround, this, frame.get(), &there);
        world.send(hitGround_, this, frame.get(), &there);
    }

    world::MessageList hitCar_, hitGround_, destroyedCar_;  // +14, +1c, +24
    bool spent_ = false;                                    // +2c
    world::Ref<world::Pack> shooter_;                       // +30
    world::Ref<world::Func> weapon_;                        // +34
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Bullet, rerun::funcs::BulletShared, rerun::funcs::Bullet);
}
