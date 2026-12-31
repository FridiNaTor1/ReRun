// Cleavers, Buzz Saw and Portable Hole, and the later versions' Javelin and TNT Sheep: an arm of two hinges for each hand, that winds up, throws, and reaches for the next one
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/grenade.h"
#include "funcs/harpoon.h"
#include "funcs/later_aim.h"
#include "funcs/match_parts.h"
#include "funcs/pull.h"
#include "funcs/throw.h"
#include "funcs/thrown.h"
#include "funcs/walker.h"
#include "funcs/weapon.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::SoftBody;
using physics::SoftForm;
using physics::SoftPoints;
using physics::V3;

constexpr uint8_t kGrenade = 4;
constexpr uint8_t kCleavers = 0x13, kSaw = 0x15, kHole = 0x18;  // Weapon::Shared::name
constexpr uint8_t kJavelin = 0x0d, kSheep = 0x12;               // only in the later versions
constexpr float kNever = 1e15f;                                 // 0x27c660
constexpr float kWindsUp = 0.1f;                                // 0x27c650
constexpr std::array<float, 2> kLetsGo{0.13333334f, 0.13333334f};  // 0x27c654: a hole's is the second
constexpr float kStrokeEnds = 0.53333336f;                      // 0x27c65c
// Where the hinges go, by kind: Cleavers, Buzz Saw, Portable Hole
constexpr std::array<float, 3> kRestShoulder{0, 0, 0}, kRestElbow{-0.675f, -0.25f, -0.75f};    // 0x27c664, 0x27c690
constexpr std::array<float, 3> kBackShoulder{1, 1, -1}, kBackElbow{1, 1, -0.25f};              // 0x27c670, 0x27c69c
constexpr std::array<float, 3> kThrowShoulder{-2, -2, -0.5f}, kThrowElbow{0.625f, 0.625f, 0.5f};  // 0x27c67c, 0x27c6a8
constexpr float kCatchShoulder = -0.25f, kCatchElbow = 0.5f;    // 0x27c688, 0x27c6b4: held out for one that comes back
constexpr float kReach = -2;                                    // 0x27c68c: both, for the next one
constexpr float kRestRoot = 2, kBackRoot = 3, kThrowRoot = 0.75f;  // 0x27c6b8 to 0x27c6c0: a hole's launcher turns as a whole

// What the later versions have otherwise (HD 0x424f04, 0x6f680)
constexpr float kLaterWindsUp = 0.2f, kLaterLetsGo = 0.266667f;

struct LauncherShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string missile;                                      // +60
    int count = 3;                                            // +68
    V3 place{0, 0, 0.5f};                                     // +6c: of a missile in its hand
    float reload = 3;                                         // +78: seconds
    world::Ref<world::Object> loaded, aborted, throws;        // +7c, +84, +8c: nothing plays the second
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_missilePid", missile), f("m1_missileCount", count), f("m1_missilePosition", place), f("m1_reloadDelay", reload);
        f("loadSound", loaded), f("m1_abortSound", aborted), f("m1_throwSound", throws);
        stepList = 2;  // 0x9ba90
        if (world.setup.rules.overdrive()) {  // HD 0x6e9c0
            if (name == kCleavers) count = 14, reload = 3;
            if (name == kSaw || name == kHole) count = 3, reload = 1.5f;
            if (name == kGrenade) count = 10, reload = 0;
        }
        if (name == kJavelin) count = 10, reload = 2;
        if (name == kSheep) count = 3, reload = 1.75f;
    }
};

class Launcher final : public Weapon, public Hands {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().count)}; }  // 0x9b7a0
    int killLine() override { return 0xdd; }                                                                           // 0x9b870

    void runs(bool on) override {  // 0x9ca70
        if (on) {
            left_ = data().count;  // 0x9ca30
            for (size_t i = 0; i < hands(); i++) reload(i);
        } else {
            for (Hand& hand : hands_) hand.missile = {};
        }
        Weapon::runs(on);
    }

    void linksChanged() override {
        Weapon::linksChanged();
        // PS2 0x289070, HD 0x6e7a8 assign the sheep on loading. Here the launcher may still be waiting to attach then.
        if (data().name != kSheep || pack()->isRoot()) return;
        if (const auto& sheep = hands_[0].missile)
            if (auto* fuse = dynamic_cast<Exploder*>(sheep->find("jh_Exploder", false)); fuse && !fuse->by)
                fuse->by = pack()->rootPack(), fuse->weapon = this;
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x9b8f0
        if (message.kind != world::MessageKind::SetSwitch) return Func::receive(message, delivery);
        if (static_cast<const world::SetSwitch&>(message).value != 1 || !holds(next_) || hands_[next_].since != 0) return;
        hands_[next_].since = static_cast<float>(static_cast<double>(world.time()) - 0.0078125);
        if (++next_ >= hands()) next_ = 0;
    }

    void step() override;

    int handOf(const world::Pack& missile) const override {
        for (size_t i = 0; i < hands(); i++)
            if (hands_[i].missile.get() == &missile) return static_cast<int>(i);
        return -1;
    }
    const physics::Frame& placeOf(size_t hand) const override { return elbow(hand); }
    void catchIt(size_t hand) override { reload(hand); }

    void drop() override {
        Weapon::drop();
        for (Hand& hand : hands_) hand.missile = {};
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(left_), h.add(next_);
        for (const Hand& hand : hands_) h.add(hand.missile), h.add(hand.since), h.add(hand.reloads);
    }

private:
    struct Hand {
        world::Ref<world::Pack> missile;  // +24
        float since = 0;                  // +2c: it throws; 0: it does not
        float reloads = kNever;           // +34: when it takes the next one
    };
    const LauncherShared& data() const { return static_cast<const LauncherShared&>(*shared); }
    size_t hands() const { return data().name == kCleavers || data().name == kJavelin ? 2 : 1; }
    bool later() const { return world.setup.rules.overdrive(); }
    size_t kind() const { return data().name == kSaw ? 1 : data().name == kHole ? 2 : 0; }
    physics::Frame& shoulder(size_t hand) const { return *pack()->root().body->children.at(hand); }
    physics::Frame& elbow(size_t hand) const { return *shoulder(hand).children.at(0); }  // 0x9be80
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
    }
    bool holds(size_t hand) const {  // 0x9b830
        const world::Pack* missile = hands_[hand].missile.get();
        return missile && missile->active && missile->holder() == pack();
    }
    void reload(size_t hand);
    void bendCar(const V3& far, float upper, float lower, double frequency, double damping);
    void letGo(size_t hand);
    void letGoLater(size_t hand);
    void armGrenade(world::Pack& missile, world::Pack& by);
    void bendLater(const V3& middle, const V3& end);

    int left_ = 0;                // +1c
    uint32_t next_ = 0;           // +20: whose turn it is
    std::array<Hand, 2> hands_;
};

// 0x9b7e0
void pullHinge(physics::Frame& hinge, float to, double frequency, double damping, f32 more = 0) {
    physics::MovingJoint& joint = physics::jointOf(hinge);
    const physics::SpringGains gains = physics::springGains(frequency, damping, {physics::kStepSeconds, physics::kStepRate});
    const f32 push = (to - joint.angles()[0]) * gains.way - joint.speeds()[0] * gains.speed + more;
    joint.push(&push, 4);
}

// A new one from the batch, or the thrown one that has come back
void Launcher::reload(size_t hand) {  // 0x9beb0
    hands_[hand].reloads = kNever;
    physics::Pose place{data().place, {1, 0, 0, 0}};
    constexpr float kHalf = std::numbers::pi_v<float> / 2, kQuarter = std::numbers::pi_v<float> / 4;
    if (data().name == kSaw) {
        turnAbout(place.turn, 0, -kHalf);
    } else if (data().name == kJavelin) {  // HD 0x6e314
        turnAbout(place.turn, 0, -kHalf), turnAbout(place.turn, 1, -kQuarter);
    } else if (data().name == kSheep) {  // HD 0x6e278
        turnAbout(place.turn, 0, -kHalf), turnAbout(place.turn, 2, 1.1780972f);
    } else if (data().name == kHole) {
        turnAbout(place.turn, 2, kHalf), turnAbout(place.turn, 1, -kQuarter), turnAbout(place.turn, 0, kQuarter);
    } else {
        turnAbout(place.turn, 0, -kHalf), turnAbout(place.turn, 1, -1.1780972f);
    }
    if (hand) place.position.z = place.position.z * -1.0;
    physics::Frame& to = elbow(hand);
    world::Ref<world::Pack>& missile = hands_[hand].missile;
    if (missile && missile->active) {
        // The arm and the car give way to it
        world.shakePad(pack()->rootPack(), 0, 0.75f, 0.2f, 3);
        missile->standAside(true);
        const V3 speed = missile->root().speed().linear;
        const V3 about = axisZ(to.pose.turn), whirls = cross({0, 0, 1}, speed);
        const double blow = (whirls.z * about.z + whirls.y * about.y + about.x * whirls.x) * 0.25;
        const f32 push = std::clamp(blow, -6.0, 6.0) * physics::kStepRate;
        physics::jointOf(to).push(&push, 7);
        physics::jointOf(*to.parent).push(&push, 7);
        if (const world::Pack* car = holder()) {
            if (SoftBody* body = world.space->softBodies().bend(*car->root().body)) {
                V3 way = rotateBack(car->root().place().turn, speed);
                normalizeFlat(way);
                const f32 half = world.space->softBodies().shape(*car->root().body)->half.x, side = hand ? half : f32(-half);
                swell(*body, 4, 4, 0.5);
                const std::array<V3, 3> by{V3{0, 0, 0}, V3{0, -side, half * -0.5}, V3{way.x * half, half * 3.0 * way.y + side * 0.5, half + half}};
                if (const auto bent = body->bent(by, true)) funcs::push(*body, *bent);
            }
        }
    } else {
        missile = world.makeBatch(data().missile);
        if (missile && later()) {  // HD 0x6e7a4: it grows out of the hand
            if (auto* javelin = dynamic_cast<Harpoon*>(missile->find("dp_harpoon", false))) javelin->thrown = javelin->switchedOff = true;
            if (SoftBody* body = world.space->softBodies().bend(*missile->root().body)) body->scale({0, 0, 0}), swell(*body, 2, 7, 0);
            missile->standAside(true);
        }
    }
    if (missile) missile->attachLater(*to.owner, place);
    if (pack()->rootPack()->player) hear(data().loaded, worldPoint());
}

void Launcher::letGo(size_t hand) {  // 0x9bc40
    const world::Ref<world::Pack> missile = hands_[hand].missile;
    if (!missile) return;
    world::Births::record(pack(), *missile, data().name == kGrenade ? kGrenadeEvent : data().missile);
    if (later()) return letGoLater(hand);
    const bool hole = data().name == kHole;
    world::Pack* const by = pack()->rootPack();
    if (data().name == kGrenade) armGrenade(*missile, *by);
    else if (auto* thrown = dynamic_cast<Thrown*>(missile->find(hole ? "dp_portableHole" : "dp_torpedo", false))) thrown->thrown(hole ? nullptr : target(), *by, *this);
    if (hole) world.shakePad(by, 0.2f, 0.1f, 0.25f, 6);
    world.shakePad(by, 0.125f, 0.5f, 0.2f, 3);
    if (left_ > 0) {
        left_--;
        hands_[hand].reloads = static_cast<float>(static_cast<double>(world.time()) + data().reload);
    }
    missile->detachLater(false);
    if (data().name != kCleavers || left_ == 0) hands_[hand].missile = {};  // cleavers come back
}

// Later discs use this arm under both rule sets. The grenade's fuse
// starts at release, even when the arm detaches it at the end of the step.
void Launcher::armGrenade(world::Pack& missile, world::Pack& by) {
    missile.sendSpawned(frame.get(), this);
    if (auto* exploder = dynamic_cast<Exploder*>(missile.find("jh_Exploder", false))) exploder->by = &by, exploder->weapon = this;
    notifyLaunch(missile);
}

// HD 0x6ed38. What it throws leaves the hand at once with its whole speed
void Launcher::letGoLater(size_t hand) {
    const world::Ref<world::Pack> missile = std::exchange(hands_[hand].missile, {});
    world::Pack& by = *pack()->rootPack();
    world.shakePad(&by, 0.75f, 0, 0.125f, 3);
    missile->detach(false);
    physics::Pose place = missile->root().place();
    physics::Motion speed;
    const V3 from = place.position, own = physics::speedAt(*by.root().body, from), ahead = axisX(by.root().place().turn);
    if (data().name == kJavelin) {
        V3 way = ahead;
        double fast = 64;
        if (const world::Pack* at = target()) {
            way = throwAt(by, from, own, *at, fast);
            fast = std::sqrt(dot(way, way));
            physics::normalize(way);
            way = notFarFrom(ahead, way);
        }
        place.turn = physics::bringX(way);
        missile->setPlace(place);
        speed.linear = way * fast + own;
        if (auto* javelin = dynamic_cast<Harpoon*>(missile->find("dp_harpoon", false))) {
            javelin->by = &by, javelin->weapon = this;
            sendSwitch(*javelin, 1);
        }
    } else if (data().name == kHole) {
        if (auto* hole = dynamic_cast<Thrown*>(missile->find("dp_portableHole", false))) hole->thrown(nullptr, by, *this);
        const V3 up = axisZ(by.root().place().turn);
        place.turn = physics::bringZ(up);  // PS2 0x1f2900, no yaw from the car
        missile->setPlace(place);
        V3 way = ahead;
        if (const auto* at = target()) way = notFarFrom(ahead, shotAt(by, from, own, *at, data().shotSpeed).way);
        speed = {own + way * 32.0 + V3{0, 0, 4}, up};
    } else if (data().name == kCleavers || data().name == kGrenade) {  // PS2 0x289860
        const bool grenade = data().name == kGrenade;
        V3 way = ahead;
        if (const auto* at = target()) way = notFarFrom(ahead, shotAt(by, from, {}, *at, data().shotSpeed).way);
        speed.linear = own + way * (grenade ? 32.0 : 64.0);
        speed.angular = axisY(place.turn) * (grenade ? 4.0 : 16.0);
        if (grenade) {
            speed.linear.z += 4;
            armGrenade(*missile, by);
        } else {
            if (auto* blade = dynamic_cast<Thrown*>(missile->find("dp_torpedo", false))) blade->thrown(target(), by, *this);
            if (left_ > 1) hands_[hand].missile = missile;
        }
    } else if (data().name == kSaw) {
        if (auto* saw = dynamic_cast<Thrown*>(missile->find("dp_torpedo", false))) saw->thrown(target(), by, *this);
        // PS2 0x289860 computes a turn for the saw and sheep but leaves both in the hand's orientation.
        speed.linear = own + ahead * 32.0 + V3{0, 0, 1};
        if (Car* car = carOf(*missile)) sendSwitch(*car, 1);
    } else {
        if (auto* thrown = dynamic_cast<Thrown*>(missile->find("dp_torpedo", false))) thrown->thrown(target(), by, *this);
        speed.linear = ahead * 24.0 + own + V3{0, 0, 16};
        if (Walker* walker = walkerOf(*missile)) {
            sendSwitch(*walker, 1);
            walker->takeOver(0.5, 2, 0x0f);
        }
    }
    physics::pushToSpeed(*missile->root().body, speed, 4);
    if (left_ > 0) {
        left_--;
        hands_[hand].reloads = static_cast<float>(static_cast<double>(world.time()) + data().reload);
    }
    missile->standAside(false);
    world.space->ignore(*missile->body, *by.body, 1);
}

// HD 0x26b6b4: how far the car's middle and its far end go, in halves of its length
void Launcher::bendLater(const V3& middle, const V3& end) {
    const world::Pack* on = pack()->holder();
    SoftBody* body = on ? world.space->softBodies().bend(*on->root().body) : nullptr;
    if (!body) return;
    const double half = world.space->softBodies().shape(*on->root().body)->half.x;
    body->bendTo({V3{}, middle * half, end * half}, 10, 0);
}

// Its far end goes there and the two corners before it a part of that way
void Launcher::bendCar(const V3& far, float upper, float lower, double frequency, double damping) {
    const world::Pack* on = pack()->holder();
    SoftBody* body = on ? world.space->softBodies().bend(*on->root().body) : nullptr;
    if (!body) return;
    swell(*body, 4, frequency, damping);
    push(*body, {{0, SoftForm::Curved}, {{}, {}, {}, {}, far * static_cast<double>(lower), far * static_cast<double>(upper), far}});
}

void Launcher::step() {  // 0x9c1e0
    const size_t kind = this->kind();
    const bool hole = kind == 2, later = this->later();
    const float windsUp = later ? kLaterWindsUp : kWindsUp, letsGo = later ? kLaterLetsGo : kLetsGo[hole];
    physics::Frame& root = *pack()->root().body;
    for (size_t i = 0; i < hands(); i++) {
        Hand& hand = hands_[i];
        physics::Frame &shoulder = this->shoulder(i), &elbow = this->elbow(i);
        if (hand.since > 0) {
            const double since = static_cast<double>(world.time()) - hand.since;
            const float time = static_cast<float>(since);
            if (since <= windsUp) {
                pullHinge(shoulder, kBackShoulder[kind], 10, 0.75), pullHinge(elbow, kBackElbow[kind], 10, 0.75);
                if (hole) pullHinge(root, kBackRoot, 10, 0.75);
                if (static_cast<double>(world.stepLength()) + time > windsUp) hear(data().throws, worldPlace().position);
                const bool right = hole != (i != 0);
                if (later) {
                    bendLater({-0.5, 0, 1}, {-1, right ? 0.5 : -0.5, 1.5});
                    continue;
                }
                bendCar({-1.5f, right ? 0.25f : -0.25f, 0.75f}, right ? 0.875f : 0.5f, right ? 0.5f : 0.875f, 10, 0.75);
                continue;
            }
            if (time > letsGo && holds(i)) letGo(i);
            if (time > kStrokeEnds) {
                hand.since = 0;
                if (left_ <= 0 && !holds(0) && !holds(1)) return pack()->detachLater(true);
            }
            const double frequency = hole ? 6 : 8, damping = hole ? 0.5 : 1;
            pullHinge(shoulder, kThrowShoulder[kind], frequency, damping), pullHinge(elbow, kThrowElbow[kind], frequency, 1);
            if (hole) pullHinge(root, kThrowRoot, frequency, damping);
            if (time < letsGo && later) bendLater({0.75, 0, -0.5}, {1.5, 0, 0});
            else if (time < letsGo) bendCar({2, 0, -0.25f}, 0.5f, 0.5f, frequency, damping);
        } else if (hand.reloads - 0.5 <= world.time()) {
            pullHinge(shoulder, kReach, 4, 1), pullHinge(elbow, kReach, 4, 1);
            if (world.time() > hand.reloads) {
                hand.missile = {};
                reload(i);
            }
        } else {
            bool comes = false;
            if (const world::Pack* missile = hand.missile.get(); missile && missile->active && !missile->holder()) {
                const V3 way = missile->root().place().position - pack()->root().place().position, &speed = missile->root().speed().linear;
                comes = speed.z * way.z + speed.y * way.y + way.x * speed.x < 0;
            }
            if (comes) {
                pullHinge(shoulder, kCatchShoulder, 2, 1), pullHinge(elbow, kCatchElbow, 2, 1);
            } else if (later) {  // HD 0x700dc to 0x7029c
                double bows = world.beat.struck() ? world.beat.strength() * -0.5 : 0, raised = holds(i) ? 0 : -1;
                if (data().name == kJavelin) bows += 0.175, raised -= 0.125;
                if (hands() > 1 && i != next_) raised -= 0.25;
                const double load = data().name == kSheep ? 0.001953125 : 0.0078125;
                pullHinge(shoulder, static_cast<float>(physics::hingeLoad(shoulder) * load + raised + bows), 6, 0.25);
                pullHinge(elbow, static_cast<float>(physics::hingeLoad(elbow) * load + kRestElbow[kind] - bows), 6, 0.25);
            } else {
                pullHinge(shoulder, holds(i) ? kRestShoulder[kind] : -1, 2, 0.675f, physics::hingeLoad(shoulder) * 0.75);
                pullHinge(elbow, kRestElbow[kind], 2, 0.675f, physics::hingeLoad(elbow) * 0.75);
            }
        }
    }
    if (hole) {
        if (root.priority < 4) pullHinge(root, kRestRoot, 1, 1);
        return;
    }
    // It turns to whom the driver has chosen
    if (const world::Pack* at = target(); at && root.parent) {
        const V3 way = rotateBack(root.parent->pose.turn, aim(*at, 0));
        const f32 angle = physics::arcTangent(way.y, way.x);
        const float most = later ? 0.5f : 0.375f;
        pullHinge(root, std::clamp(angle.value(), -most, most), 8, 1);
    } else {
        pullHinge(root, 0, 1, 1);
    }
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponTorpedoLauncher, rerun::funcs::LauncherShared, rerun::funcs::Launcher);
}
