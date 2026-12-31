// The piranhas in the water of the jungle: they jump at every car that is deep enough in it. One that stays too slow for too long they pull under
// and eat. The fish are only packs that fly by
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/liquid.h"
#include "funcs/points.h"
#include "funcs/weapon.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;
using world::Pack;

struct PiranhaShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t score = 0;                    // +34
    std::string fish;                     // +38
    float every = 0;                      // +40: seconds between two fish
    float everyMessage = 0;               // +44
    int32_t count = 0;                    // +48: at once
    float jump = 0;                       // +4c: the height they go for
    float depth = 0;                      // +50: so far under the water they begin
    float radius = 0, radiusSpread = 0;   // +54, +58: around the car
    V3 speed, speedSpread;                // +5c, +68
    float leastDepth = 0;                 // +74: from here on a car is in it
    float safeSpeed = 0, safeSeconds = 0;  // +78, +7c
    float pullDepth = 0, pullSeconds = 0;  // +80, +84
    float respawn = 0;                    // +88: seconds
    V3 rumble;                            // +8c
    mutable world::MessageList whenPulled, whenEaten, whenJumping;  // +98, +a0, +a8

    void load(world::Fields& f) override {
        f("m1_killScoreId", score), f("m1_piranhaPid", fish), f("m1_spawnRate", every), f("m1_spawnMsgRate", everyMessage), f("m1_spawnCount", count);
        f("m1_jumpHeight", jump), f("m1_spawnDepth", depth), f("m1_spawnRadius", radius), f("m1_spawnRadiusOffset", radiusSpread);
        f("m1_linSpeed", speed), f("m1_linSpeedOffset", speedSpread), f("m1_minDepth", leastDepth), f("m1_minSafeSpeed", safeSpeed), f("m1_safeTime", safeSeconds);
        f("m1_pullDepth", pullDepth), f("m1_pullTime", pullSeconds), f("m1_respawnDelay", respawn), f("m1_killRumble", rumble);
        f("m1_pullMsgs", whenPulled), f("m1_killMsgs", whenEaten), f("m1_spawnMsgs", whenJumping);
    }
};

double squaredSpeed(const Pack& pack) {
    const V3& v = pack.root().speed().linear;
    return static_cast<double>(v.z) * v.z + static_cast<double>(v.y) * v.y + static_cast<double>(v.x) * v.x;
}

struct Piranhas final : world::Func {
    using Func::Func;

    void packActive(bool) override { changed(); }
    void linksChanged() override { changed(); }

    void drop() override {
        water_ = {}, pulled_.clear(), slow_.clear();
        Func::drop();
    }

    void step() override {  // 0xcdce0
        if (!water_) water_ = pack()->find("jh_Liquid", false);
        const Basin* basin = dynamic_cast<Basin*>(water_.get());
        if (!basin) return;
        const PiranhaShared& s = data();
        const double now = world.time();
        const bool jumps = s.every <= now - lastFish_, tells = s.everyMessage <= now - lastMessage_;
        if (!jumps && !tells) return;  // the whole of it: who is pulled under goes down in jerks, too
        const auto inside = basin->inside();
        for (size_t i = inside.size(); i-- > 0;) {
            Pack* car = inside[i].get();
            if (!car || car->kind() != 6 || !(s.leastDepth <= basin->depthOf(*car))) continue;
            if (jumps) spawn(*car);
            const bool slow = squaredSpeed(*car) < static_cast<double>(s.safeSpeed) * s.safeSpeed;
            if (world.setup.rules.overdrive()) {
                // HD 0x134b60, PS2 0x305c60. A bite at low speed replaces being pulled under.
                if (!slow || !world.beat.evenOffbeat()) continue;
                wound(*car, {0x1.999998p-2, 0, nullptr, pack()->find("dwKillCommentary", false)});
            } else if (slow) {
                if (std::none_of(slow_.begin(), slow_.end(), [&](const Slow& one) { return one.car.get() == car; }))
                    slow_.push_back({car, world.time(), s.safeSeconds});
                continue;
            }
            if (!tells) continue;
            world::Delivery there{car->root().place(), {}};
            // The later versions tell of a bite what the Xbox tells of a car that is pulled under: the sound of the attack
            const bool bitten = world.setup.rules.overdrive();
            if (!bitten) there.place.position.z = worldPoint().z;
            world.send(bitten ? s.whenPulled : s.whenJumping, this, &car->root(), &there);
            lastMessage_ = world.time();
        }
        for (size_t i = slow_.size(); i-- > 0;) {
            Pack* car = slow_[i].car.get();
            if (car && car->active && isInside(*basin, *car) && s.leastDepth <= basin->depthOf(*car) && static_cast<double>(s.safeSpeed) * s.safeSpeed > squaredSpeed(*car)) {
                if (!(slow_[i].seconds < now - slow_[i].since)) continue;
                pull(*car);
            }
            slow_.erase(slow_.begin() + static_cast<ptrdiff_t>(i));
        }
        pullUnder();
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(water_), h.add(lastFish_), h.add(lastMessage_);
        for (const Pulled& one : pulled_) h.add(one.car), h.add(one.since), h.add(one.from);
        for (const Slow& one : slow_) h.add(one.car), h.add(one.since), h.add(one.seconds);
    }

private:
    struct Pulled {
        world::Weak<Pack> car;
        float since;
        f32 from;  // its height then
    };
    struct Slow {
        world::Weak<Pack> car;
        float since, seconds;
    };
    const PiranhaShared& data() const { return static_cast<const PiranhaShared&>(*shared); }
    const Func& water() const { return *water_; }

    void changed() {  // 0xcd580
        if (pack()->active) water_ = {};
        else pulled_.clear();
    }

    static bool isInside(const Basin& basin, const Pack& car) {
        for (const auto& one : basin.inside())
            if (one.get() == &car) return true;
        return false;
    }

    void spawn(const Pack& car) {  // 0xcc720
        const PiranhaShared& s = data();
        lastFish_ = world.time();
        for (int32_t i = 0; i < s.count; i++) {
            physics::Pose from = car.root().place();
            from.position.z = static_cast<double>(water().worldPoint().z) - s.depth;
            const double angle = aside(world.random) * static_cast<double>(std::numbers::pi_v<float>);
            const double far = aside(world.random) * s.radiusSpread + s.radius;
            from.position.x = physics::cosine(angle) * far + from.position.x;
            from.position.y = physics::sine(angle) * far + from.position.y;
            V3 speed = aside(world.random, s.speed, s.speedSpread);
            const bool later = world.setup.rules.overdrive();
            if (later) speed.z = speed.z * 0.75;  // PS2 0x305600
            // To where the car will be when the fish is there
            V3 at = car.root().place().position;
            at.z = s.jump;
            const double dx = static_cast<double>(at.x) - from.position.x;
            const f32 dy = static_cast<double>(at.y) - from.position.y, fast = std::sqrt(speed.x * speed.x + speed.y * speed.y + speed.z * speed.z);
            const f32 part = std::sqrt(dx * dx + dy * dy) / fast;
            V3 way = car.root().speed().linear;
            f32 goes = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
            if (goes > 0.0) {
                if (goes >= s.safeSpeed) goes = s.safeSpeed;
                physics::normalize(way);
                const f32 beside = goes * way.y * part;
                at.x = goes * way.x * part + at.x;
                at.y = at.y + beside;
                at.z = at.z + part * 0.0;
            }
            V3 to = at - from.position;
            physics::normalize(to);
            from.turn = physics::bringXY(to, {0, 0, 1});
            if (later) {  // only a picture that turns head over tail
                if (const pita::Pack* mesh = world.meshOf(s.fish))
                    world.bursts.debris(world, *mesh, from, {physics::rotate(from.turn, speed), physics::axisY(from.turn) * 3.0}, 1);
                continue;
            }
            throwBatch(world, s.fish, from, {physics::rotate(from.turn, speed), {}});
        }
    }

    void pull(Pack& car) {  // 0xcd980
        for (const Pulled& one : pulled_)
            if (one.car.get() == &car) return;
        pulled_.push_back({&car, world.time(), car.root().place().position.z});
        world::Delivery there{car.root().place(), {}};
        there.place.position.z = water().worldPlace().position.z;
        using Control = physics::CarControl;
        if (Car* wheels = carOf(car))
            wheels->takeOver(1e6f, 2, Control::kStiff | Control::kDisableDriving | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        world.space->swapJoint(*car.root().body, physics::JointKind::Ball);
        world.send(data().whenPulled, this, &car.root(), &there);
    }

    void pullUnder() {  // 0xcd290
        const PiranhaShared& s = data();
        for (size_t i = pulled_.size(); i-- > 0;) {
            const world::Ref<Pack> car = pulled_[i].car.get();
            if (car && car->active) {
                if ((world.ticks() & 7) == 0) spawn(*car);
                const double exact = (static_cast<double>(world.time()) - pulled_[i].since) / s.pullSeconds;
                if (exact <= 1.0) {
                    const f32 part = exact, from = pulled_[i].from;
                    car->body->place.position.z = (static_cast<double>(water().worldPoint().z) - s.pullDepth - from) * part + from;
                    const f32 x = aside(world.random) * 5.0, y = aside(world.random) * 5.0, z = aside(world.random) * 5.0;
                    V3 up{x, y, z};
                    const f32 strength = aside(world.random);
                    physics::normalize(up);
                    turnUp(*world.space, *car->root().body, up, f32(strength * 60.0).value());
                    if (world::Camera* camera = world.cameraOf(car.get())) camera->goTo(camera->wanted, nullptr, false, 2);
                    continue;
                }
                eat(*car);
            }
            pulled_.erase(pulled_.begin() + static_cast<ptrdiff_t>(i));
        }
    }

    void eat(Pack& car) {  // 0xccef0
        const PiranhaShared& s = data();
        world::Delivery there{car.root().place(), {}};
        there.place.position.z = water().worldPlace().position.z;
        world.send(s.whenEaten, this, &car.root(), &there);
        Func* weapon = pack()->find("dwKillCommentary", false);
        if (auto* custom = dynamic_cast<CustomCar*>(car.find("dp_CustomCar", false))) {  // its pieces lie around
            const physics::Pose at = car.root().place();
            for (const std::string& piece : custom->pieceBatches()) {
                physics::Pose lies = at;
                physics::turnAbout(lies.turn, 2, f32(aside(world.random) * static_cast<double>(std::numbers::pi_v<float>)).value());
                const V3 ahead = physics::axisX(lies.turn);
                V3& to = lies.position;
                to.x = static_cast<double>(s.radius) * ahead.x + to.x;
                to.y = static_cast<double>(s.radius) * ahead.y + to.y;
                to.z = static_cast<double>(s.radius) * ahead.z + to.z;
                to.z = aside(world.random) * s.radius + to.z;
                throwBatch(world, piece, lies, {});
            }
        }
        world.shakePad(&car, s.rumble.x.value(), s.rumble.y.value(), s.rumble.z.value(), 8);
        car.returnDelay = s.respawn;
        car.setDamage(5, nullptr, weapon, pointsFor(s.score));
    }

    std::vector<Pulled> pulled_;               // +14
    world::Weak<Func> water_;                  // +18
    std::vector<Slow> slow_;                   // +1c
    float lastFish_ = 0, lastMessage_ = 0;     // +20, +24
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_PiranhaController, rerun::funcs::PiranhaShared, rerun::funcs::Piranhas);
}
