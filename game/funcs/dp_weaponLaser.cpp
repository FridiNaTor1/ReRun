// The laser: shoots from its two barrels in turn, as long as it is held; lifts them to its target
#include <cmath>

#include "funcs/laser_bolt.h"
#include "funcs/pull.h"
#include "funcs/sprite.h"
#include "funcs/switches.h"
#include "funcs/weapon.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

struct LaserShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    int32_t uses = 0;                       // +60
    float speed = 0;                        // +64
    V3 left, right;                         // +68, +74: only their x: how far before the barrel
    std::string bolt, muzzle;               // +80, +88
    world::Ref<world::Object> shot;         // +90
    world::MessageList fired;
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        if (f.has("m1_laserBoltPid")) {
            float offset = 0, rest = 0, damping = 0, firing = 0, firingDamping = 0;
            int32_t recoilLeft = 0, recoilRight = 0;
            f("m1_laserBoltPid", bolt), f("m1_startAmmo", uses), f("m1_laserSpeed", speed), f("m1_shotOffset", offset);
            f("m1_fireMsgs", fired), f("m1_laserMuzzleFxPid", muzzle);
            f("m1_restActuateFrequency", rest), f("m1_restActuateDamping", damping);
            f("m1_firingActuateFrequency", firing), f("m1_firingActuateDamping", firingDamping);
            f("m1_leftRecoilMotionId", recoilLeft), f("m1_rightRecoilMotionId", recoilRight);
            left.x = right.x = offset;
            return;
        }
        if (world.setup.rules.overdrive()) {
            between = 0.08f, farthest = 64;
            aside = above = 0x1.c76236p+2f, tolerance = 0x1.95072p+7f;
        }
        f("m1_maxUses", uses), f("m1_laserSpeed", speed), f("m1_leftShotOffset", left), f("m1_rightShotOffset", right);
        f("m1_laserPid", bolt), f("m1_laserMuzzlePid", muzzle), f("m1_soundFire", shot);
    }
};

class Laser final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().uses)}; }  // 0xa1960
    int killLine() override { return 0x102; }  // 0xa1980

    void packActive(bool active) override {  // 0xa2230
        if (!active) barrels_ = {};
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xa2460
        if (message.kind == world::MessageKind::Spawned) {
            comeOut(*pack());
            take();
        } else if (message.kind == world::MessageKind::Damage) {
            const int state = static_cast<const world::Damage&>(message).newState;
            if (state == 5 || state == 3) goAway();
            else if (state == 4 || state == 2) held_ = false;
        } else if (message.kind == world::MessageKind::SetSwitch) {
            if (static_cast<const world::SetSwitch&>(message).value != 1) held_ = false;
            else if (!held_) held_ = true, rest();
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xa2120
        if (held_) {
            if (!waits_) {
                since_ = world.time();
                waits_ = true;
                until_ = static_cast<float>(static_cast<double>(world.time()) + common().between);
                shoot();
            } else {
                now_ = world.time();
                if (until_ < now_) rest();
            }
        }
        const world::Pack* at = target();
        if (!at) return pack()->setSignal(1, 0);
        const V3 there = pointBack(pack()->root().place(), at->middle());
        const V3& own = common().place.position;
        const double x = static_cast<double>(there.x) - own.x, y = static_cast<double>(there.y) - own.y, z = static_cast<double>(there.z) - own.z;
        pack()->setSignal(1, static_cast<float>(physics::arcTangent(z, std::sqrt(y * y + x * x))));
    }

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(held_), h.add(second_), h.add(empty_), h.add(waits_);
        h.add(left_), h.add(until_), h.add(since_), h.add(now_);
    }

private:
    const LaserShared& data() const { return static_cast<const LaserShared&>(*shared); }

    void rest() { waits_ = false, until_ = 1e6f, since_ = 0, now_ = 0; }

    void take() {  // 0xa2340
        left_ = data().uses;
        held_ = false, second_ = false, empty_ = false;
        until_ = static_cast<float>(world.time() + 0.125);
        waits_ = true;
        since_ = world.time();
        barrels_ = {};
        for (const world::Ref<world::Frame>& one : pack()->frames) {
            const uint8_t which = one->shared->data.byte(0x2a);
            if (which == 5) barrels_[1] = one.get();
            else if (which == 6) barrels_[0] = one.get();
        }
    }

    void goAway() {  // 0xa1940
        if (!packInactive && pack()) pack()->detachLater(true);
    }

    static void advance(V3& at, double x, double y, double z) {
        const f32 up = z;
        at = {x + at.x, y + at.y, static_cast<double>(up) + at.z};
    }

    void shoot() {  // 0xa1cd0
        const LaserShared& s = data();
        const world::Ref<world::Pack> bolt = world.makeBatch(s.bolt);
        if (!bolt) return;
        world::Births::record(pack(), *bolt, s.bolt);
        physics::Pose place = worldPlace();
        if (const world::Frame* barrel = barrels_[second_ ? 1 : 0].get()) place = barrel->place();
        switchSlot(*pack(), second_ ? 0xf : 0x10, true);
        const double before = second_ ? s.left.x : s.right.x;
        V3 way = axisX(place.turn);
        advance(place.position, way.x * before, way.y * before, way.z * before);
        const double step = world.stepLength();
        turnAbout(way, 2, f32(2 * (step * frame->speed().angular.z)));  // where it looks two steps from now
        const V3 own = speedAt(*frame->body, place.position);
        V3 flashes = place.position;
        advance(flashes, own.x * step, own.y * step, own.z * step);
        const std::array<V3, 4> flash{way * 2.0, way * 4.0, way * 6.0, way * 8.0};
        if (const world::Ref<world::Pack> muzzle = burst(world, s.muzzle, flashes, inFlight(world, flash))) muzzle->setSpeed({own, {}});

        if (!s.fired.empty()) world.send(static_cast<LaserShared&>(*shared).fired, this, frame.get());
        second_ = !second_;
        const f32 fastY = way.y * static_cast<double>(s.speed), fastZ = way.z * static_cast<double>(s.speed);
        const double x = way.x * static_cast<double>(s.speed) + own.x, y = static_cast<double>(fastY) + own.y, z = static_cast<double>(fastZ) + own.z;
        advance(place.position, x * step, y * step, z * step);
        const double along = way.y * y + way.z * z + way.x * x;
        bolt->setPlace(place);
        bolt->setSpeed({way * along, {}});
        bolt->activate();
        if (auto* shot = dynamic_cast<LaserBolt*>(bolt->find("dp_weaponLaserBolt", false))) shot->by = pack()->rootPack(), shot->weapon = this;
        world.space->ignore(*pack()->rootPack()->body, *bolt->body, 0.25);
        world.space->ignore(*pack()->body, *bolt->body, 0.25);
        if (const auto* sound = dynamic_cast<const world::Resource*>(s.shot.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
        if (--left_ >= 1 || empty_) return;
        empty_ = true;  // 0xa1a60
        foldAway(*pack(), 0.5f, {[](world::World&, Object* self, int) { static_cast<Laser*>(self)->goAway(); }, this, 0});
    }

    bool held_ = false;                                 // +1d
    bool second_ = false;                               // +1e: which barrel is next
    bool empty_ = false;                                // +1f
    int32_t left_ = 0;                                  // +20
    bool waits_ = false;                                // +24; +25 is only on for a moment
    float until_ = 0, since_ = 0, now_ = 0;             // +28, +2c, +30; the last two are only written
    std::array<world::Weak<world::Frame>, 2> barrels_;  // +38, +34
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponLaser, rerun::funcs::LaserShared, rerun::funcs::Laser);
}
