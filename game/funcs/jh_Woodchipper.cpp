// The woodchipper: draws in whoever comes into its mouth, spits them out in chips and is done with them after a while
#include <algorithm>
#include <bit>
#include <cmath>
#include <vector>

#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/match_parts.h"
#include "funcs/points.h"
#include "funcs/pull.h"
#include "funcs/vacuum.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/events.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::CarControl;
using physics::f32;
using physics::SoftBody;
using physics::SoftForm;
using physics::SoftPoints;
using physics::V3;
using Rumble = std::array<world::Scalar, 2>;

// Xbox woodchipper outlet. The later vacuum packs have no separate chip emitter.
struct Outlet {
    int32_t spits = 6;
    V3 chipPlace{-0.0625, 1, 0.40625}, chipWay{0, 0.70710677, 0.70710677}, chipSpeed{15, 0, 0}, chipTurning{};
    V3 placeSpread{}, speedSpread{}, turningSpread{10, 10, 10};
};

struct ChipperShared final : VacuumShared, Outlet {
    using VacuumShared::VacuumShared;
    int32_t mouth = -1;                             // +60: 1 to 3: only its shape of type 4 to 6 takes them in; -1: all of it
    float sizeTime = 0;                             // +64
    int32_t killScore = 0;                          // +68
    float bladeSpeed = 0;                           // +78
    V3 emptySize, fullSize;                         // +d4, +e4: it swells to that, again and again
    float emptyRate = 0, fullRate = 0;              // +e0, +f0: times in a second
    float emptyShake = 0, fullShake = 0;            // +f4, +f8: of its car
    Rumble emptyRumble{}, fullRumble{}, victimRumble{};  // +fc to +10c
    world::MessageList killed, first, none, chips;  // +114 to +144
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_sensorId", mouth), f("m1_sizeTime", sizeTime), f("m1_killScoreId", killScore), f("m1_startingChipTime", time), f("m1_minChipTime", least);
        f("m1_pullTime", pullTime), f("m1_bladeRevolveSpeed", bladeSpeed), f("m1_spitParticleCount", spits);
        f("m1_spitParticleLc", chipPlace), f("m1_spitParticleOrientation", chipWay), f("m1_spitParticleLinSpeed", chipSpeed), f("m1_spitParticleAngSpeed", chipTurning);
        f("m1_spitParticleLcOffset", placeSpread), f("m1_spitParticleLinSpeedOffset", speedSpread), f("m1_spitParticleAngSpeedOffset", turningSpread);
        f("m1_emptyWarpScale", emptySize), f("m1_emptyWarpFrequency", emptyRate), f("m1_fullWarpScale", fullSize), f("m1_fullWarpFrequency", fullRate);
        f("m1_emptyCarShakeFactor", emptyShake), f("m1_fullCarShakeFactor", fullShake);
        f("m1_emptyRumble", emptyRumble), f("m1_fullRumble", fullRumble), f("m1_victimRumble", victimRumble);
        f("m1_pullCarMsgs", drawnIn), f("m1_killCarMsgs", killed), f("m1_firstCarMsgs", first), f("m1_clearCarsMsgs", none);
        f("m1_startChipMsgs", started), f("m1_stopChipMsgs", stopped), f("m1_defaultChips", chips);
        if (world.setup.rules.overdrive()) {
            least = 1, between = 1;
            aside = above = 0x1.06705ap+1f, tolerance = 0x1.0d0a2cp+4f;
            shrinkTime = sizeTime;
        }
    }
};

class Woodchipper final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = value; }
    Ammo ammo() const override { return {Ammo::Time, left_, data().time}; }  // 0xde840

    void packActive(bool active) override {  // 0xdf960
        if (active) {
            world.after(world.stepLength(), {[](world::World&, Object* self, int) { static_cast<Woodchipper*>(self)->take(); }, this, 0});
        } else {
            if (runs_) stop();
            ready_ = false;
        }
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xe0a10
        if (message.kind == world::MessageKind::SetSwitch) {
            if (!ready_) return;
            const int value = static_cast<const world::SetSwitch&>(message).value;
            if (value == 1 && !runs_) start();
            if (value == 0 && runs_) stop();
        } else if (message.kind == world::MessageKind::Damage) {
            if (!ready_) return;
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!broken_ && state >= 2 && state <= 4) jam();
            else if (broken_ && state == 0) goOn();
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        if (const int mouth = data().mouth; mouth >= 0 && contact.shape->byte(0x0e) != (mouth >= 1 && mouth <= 3 ? mouth + 3 : 0)) return physics::Answer::Go;
        if (contact.otherShape->byte(0x0f) & 0x01) return physics::Answer::Ignore;
        if (contact.otherShape->byte(0x0f) & 0x10 || !ready_ || !runs_ || broken_) return physics::Answer::Stop;
        world::Pack& whom = *contact.other->owner->pack;
        if (whom.kind() == 6 || (whom.shared->brittle && physics::jointOf(*whom.root().body).ways() == 6)) drawIn(whom);
        return physics::Answer::Stop;
    }

    void step() override {  // 0xe0590
        if (!ready_ || !runs_) return;
        chip();
        if (broken_) return;
        const f32 speed = data().bladeSpeed;
        physics::jointOf(*pack()->root().body->children.front()).steer(&speed, 5);
        left_ = left_ - world.stepLength();
        if (!victims_.empty()) return shake(data().fullRumble, 8, data().fullSize, data().fullRate, data().fullShake);
        shake(data().emptyRumble, 7, data().emptySize, data().emptyRate, data().emptyShake);
        if (left_ <= 0) {
            stop();
            empty();
        } else if (stops_ && static_cast<double>(world.time()) - since_ > data().least) {
            stop();
        }
    }

    void drop() override {
        Weapon::drop();
        victims_.clear();
        by_ = {};
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(ready_), h.add(runs_), h.add(stops_), h.add(broken_), h.add(part_), h.add(brokenAt_), h.add(shake_), h.add(left_), h.add(since_), h.add(by_);
        for (const Victim& v : victims_) {
            h.add(v.who), h.add(v.part), h.add(v.place.position), h.add(v.place.turn);
            for (const std::string& chip : v.chips) h.add(chip);
        }
    }

private:
    struct Victim {
        world::Weak<world::Pack> who;
        float part = 0;               // of its way
        physics::Pose place;          // in the chipper's root
        std::vector<std::string> chips;
    };
    ChipperShared& data() const { return static_cast<ChipperShared&>(*shared); }
    void tell(world::MessageList& list) { world.send(list, this, frame.get()); }

    void take() {  // 0xdf880
        if (packInactive) return;
        world::Pack* on = pack()->holder();
        if (!on || !on->active) return;
        ready_ = true;
        runs_ = broken_ = false;
        left_ = data().time;
        part_ = static_cast<float>(static_cast<double>(world.stepLength()) / data().pullTime);
        shake_ = {};
        growOut(data().sizeTime);  // 0xde900
        pack()->hidden = false;
        by_ = on;
    }

    void empty() {  // 0xdea40
        ready_ = false;
        shrink({0, 0, 0}, data().sizeTime);
        world.after(data().sizeTime, {[](world::World&, Object* self, int) {  // 0xde9d0
                                          const auto& chipper = *static_cast<Woodchipper*>(self);
                                          if (!chipper.packInactive && chipper.pack()) chipper.pack()->detachLater(true);
                                      },
                                      this, 0});
    }

    void start() {  // 0xdf040
        if (!(data().least <= left_)) return;
        since_ = world.time();
        runs_ = true, stops_ = false;
        tell(data().started);
    }

    void stop() {  // 0xdf760
        if (!ready_) return;
        if (pack()->active && (static_cast<double>(world.time()) - since_ <= data().least || !victims_.empty())) {
            stops_ = true;  // later
            return;
        }
        runs_ = false;
        if (left_ < data().least) empty();
        tell(data().stopped);
        if (victims_.empty()) return;
        for (size_t i = 0; i < victims_.size(); i++) {
            const world::Ref<world::Pack> who = victims_[i].who.get();
            if (!who) continue;
            if (who->active) isDead(*who);
            who->setDamage(5, by_.get(), this, pointsFor(data().killScore));
        }
        tell(data().none);
    }

    void jam() {  // 0xdf450
        brokenAt_ = world.time();
        broken_ = true;
        if (!runs_) return;
        tell(data().stopped);
        if (!victims_.empty()) tell(data().none);
    }

    void goOn() {  // 0xdf090
        broken_ = false;
        since_ = static_cast<float>(static_cast<double>(brokenAt_) - world.time() + since_);
        if (runs_) tell(data().started);
    }

    void isDead(world::Pack& who) {  // 0x97310
        world.raise({0x13, by_.get(), &who.root(), {who.root().place(), {}, nullptr, nullptr}, 0});
    }

    void drawIn(world::Pack& whom);
    void chip();
    void spit(const Victim& victim);
    void squeeze(const Victim& victim);
    void shake(const Rumble& rumble, uint8_t rank, const V3& size, float rate, float much);

    bool ready_ = false, runs_ = false, stops_ = false;  // +1c to +1e
    float part_ = 0;                 // +20: of a victim's way in a step
    bool broken_ = false;            // +24
    float brokenAt_ = 0;             // +28
    V3 shake_;                       // +2c
    float left_ = 0, since_ = 0;     // +38, +3c
    std::vector<Victim> victims_;    // +40
    world::Weak<world::Pack> by_;    // +44: what it hangs on
};

void Woodchipper::drawIn(world::Pack& whom) {  // 0xe0780
    if (!runs_ || left_ <= 0) return;
    whom.setDamage(2, by_.get(), this, 0);
    physics::Frame& root = *whom.root().body;
    physics::SoftBodies& soft = world.space->softBodies();
    soft.change(root, {0, SoftForm::Block});
    soft.bendAsOne(root);
    whom.standAside(true);
    world.space->swapJoint(root, physics::JointKind::Rigid);
    if (Car* car = carOf(whom)) car->takeOver(1e6, 2, CarControl::kStiff | CarControl::kDisableDriving | CarControl::kDisableStickiness | CarControl::kDisableFlightStabilizer);
    tell(data().drawnIn);
    if (victims_.empty()) tell(data().first);
    if (world::Camera* camera = world.cameraOf(&whom)) camera->standStillFor(data().pullTime, 1);

    Victim victim;
    victim.who = &whom;
    const physics::Pose mine = pack()->root().place(), &its = whom.root().place();
    victim.place = {pointBack(mine, its.position), turnFromTo(mine.turn, its.turn)};  // 0x1dc4d0
    if (const auto* car = dynamic_cast<const world::CarParts*>(whom.find("dp_CustomCar", false))) {
        car->chips(victim.chips);
    } else {
        for (const auto& message : data().chips)
            if (const auto* spawn = dynamic_cast<const world::Spawn*>(message.get())) victim.chips.push_back(spawn->batch);
    }
    victims_.push_back(std::move(victim));
    world.shakePad(whom.rootPack(), world.number(data().victimRumble[0]), world.number(data().victimRumble[1]), data().pullTime, 8);
}

void Woodchipper::chip() {  // 0xe0200
    for (size_t i = victims_.size(); i-- > 0;) {
        Victim& victim = victims_[i];
        const world::Ref<world::Pack> who = victim.who.get();
        if (!who || !who->active) {
            victims_.erase(victims_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        victim.part = static_cast<float>(static_cast<double>(part_) + victim.part);
        if (!broken_) spit(victim);
        who->setPlace(multiply(pack()->root().place(), victim.place));
        squeeze(victim);
        if (!(victim.part >= 1)) continue;
        isDead(*who);
        who->setDamage(5, by_.get(), this, pointsFor(data().killScore));
        victims_.erase(victims_.begin() + static_cast<std::ptrdiff_t>(i));
        tell(data().killed);
        if (victims_.empty()) tell(data().none);
    }
}

void spitChips(Weapon& gun, const Outlet& s, const std::vector<std::string>& chips) {  // 0xdf4e0
    auto& world = gun.world;
    if (chips.empty()) return;
    const float count = static_cast<float>(chips.size()), last = count - 1;
    for (int32_t i = 0; i < s.spits; i++) {
        double which = static_cast<double>(world.random.next()) * count * static_cast<double>(3.051851e-05f);
        if (!(which < last)) which = last;
        if (!(which > 0)) which = 0;
        const std::string& chip = chips[static_cast<size_t>(std::nearbyint(which))];
        const V3 at = s.chipPlace + aside(world.random, {}, s.placeSpread);
        const physics::Pose place = multiply(gun.worldPlace(), {at, physics::along(s.chipWay)});
        const V3 speed = s.chipSpeed + aside(world.random, {}, s.speedSpread), turning = s.chipTurning + aside(world.random, {}, s.turningSpread);
        const V3 linear = rotate(place.turn, speed) + gun.worldSpeed().linear;
        throwBatch(world, chip, place, {linear, rotate(place.turn, turning)});
    }
}

void Woodchipper::spit(const Victim& victim) { spitChips(*this, data(), victim.chips); }

// Towards its mouth: what is nearest goes first, and all of it the longer it is in there
void Woodchipper::squeeze(const Victim& victim) {  // 0xdf170
    if (victim.part <= 0) return;
    const world::Pack& who = *victim.who.get();
    SoftBody* body = world.space->softBodies().bend(*who.root().body);
    if (!body) return;
    spring(*body, {5000, 1});
    SoftPoints points = body->rest({0, SoftForm::Block});
    const physics::Pose& place = who.root().place();
    const V3 mouth = worldPoint();
    std::vector<f32> far(points.at.size());
    f32 farthest = -1, nearest = 1e7f;
    for (size_t i = 0; i < points.at.size(); i++) {
        V3& p = points.at[i];
        p = mouth - point(place, p);
        const double way = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
        far[i] = way;
        if (way > farthest) farthest = way;
        if (way < nearest) nearest = way;
    }
    const f32 scale = 1.0 / farthest, square = static_cast<double>(victim.part) * victim.part;
    for (size_t i = 0; i < points.at.size(); i++) {
        const double by = (1.0 - (static_cast<double>(far[i]) - nearest) * scale) * 0.5 + square;
        f32 much = by;
        if (!(by < 1)) much = 1;
        else if (!(much > 0)) much = 0;
        points.at[i] = rotateBack(place.turn, points.at[i]) * much;
    }
    body->push(points, f32(body->spring.way / (physics::kStepRate - body->spring.speed)));
}

void Woodchipper::shake(const Rumble& rumble, uint8_t rank, const V3& size, float rate, float much) {  // 0xdeb20, 0xdedb0
    world.shakePad(pack()->rootPack(), world.number(rumble[0]), world.number(rumble[1]), world.stepLength(), rank);
    if (SoftBody* body = world.space->softBodies().bend(*frame->body)) {
        const double times = static_cast<double>(world.time()) * rate;
        const f32 part = times - std::nearbyint(times - 0.5);
        const f32 z = size.z - 1.0;
        const double x = (size.x - 1.0) * part;
        body->scale({f32(x) + 1.0, (size.y - 1.0) * part + 1.0, z * part + 1.0});
    }
    SoftBody* car = world.space->softBodies().bend(*pack()->rootPack()->root().body);
    if (!car) return;
    spring(*car, {1000, 0.1f});
    if (world.stepCount() & 1) {
        const auto jolt = [&] { return world.random.next() * static_cast<double>(much) * static_cast<double>(3.051851e-05f); };
        const f32 x = jolt(), y = jolt(), z = jolt();
        shake_ = {x, y, z};
    } else {
        shake_ = {-shake_.x, -shake_.y, -shake_.z};
    }
    SoftPoints by{{0, SoftForm::Curved}, std::vector<V3>(7)};
    std::fill(by.at.begin() + 2, by.at.end(), shake_);
    car->push(by, f32(car->spring.way / (physics::kStepRate - car->spring.speed)));
}

}  // namespace

bool chipCar(Weapon& chipper, world::Pack& victim) {
    auto* car = dynamic_cast<world::CarParts*>(victim.find("dp_CustomCar", false));
    if (!car) return false;
    std::vector<std::string> chips;
    car->chips(chips);
    if (chips.empty()) return false;
    if (const auto* s = dynamic_cast<const ChipperShared*>(chipper.shared.get())) spitChips(chipper, *s, chips);
    else spitChips(chipper, Outlet{}, chips);
    return true;
}

}  // namespace rerun::funcs

namespace rerun::world::funcs {
extern const FuncClass jh_Woodchipper;
constinit const FuncClass jh_Woodchipper{
    "jh_Woodchipper",
    [](World& w) -> SharedFunc* { return new rerun::funcs::ChipperShared(w); },
    [](World& w) -> Func* {
        if (w.setup.rules.overdrive()) return rerun::funcs::makeVacuum(w);
        return new rerun::funcs::Woodchipper(w);
    }};
}  // namespace rerun::world::funcs
