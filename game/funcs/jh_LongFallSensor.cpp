// Above a deep fall: a car that leaves the inner sensor and is still in the outer one, or flies where it must not, is held in the air, turned upright
// and dropped at the bottom, where it is wrecked or not. Its camera stays, or looks at it from above.
#include "funcs/long_fall.h"

#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/moves.h"
#include "funcs/weapon.h"
#include "physics/joints.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

void endFlight(const Pack& pack, const Pack* but) {
    const std::vector<Ref<Pack>> all = pack.children;
    for (const Ref<Pack>& child : all) {
        if (child.get() == but) continue;
        Func* gear = child->find("jh_FlightController", false);
        if (!gear) gear = child->find("jh_Helicopter", false);
        if (auto* flies = dynamic_cast<FlightGear*>(gear)) flies->end();
    }
}

namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t score = 0;                         // +34
    int32_t inner = 0, outer = 0, noFly = 0;   // +38, +3c, +40
    float speed = 0;                           // +44
    float turnTime = 0, dropDelay = 0;         // +48, +4c
    float cameraDelay = 0, holdCamera = 0;     // +50, +54
    std::string smoke;                         // +58
    V3 smokeAt;                                // +60
    Ref<Object> dropSound;                     // +6c
    V3 below;                                  // +74
    float nearEnough = 0;                      // +84
    V3 cameraAt;                               // +8c: towards the camera, to its side, up
    bool snap = false;                         // +98
    bool wrecks = false, wrecksOnMiss = false; // +99, +9a
    bool endsFlight = false;                   // +9b
    float returnDelay = 0;                     // +9c
    MessageList wrecked;                       // +a0
    void load(Fields& f) override {
        float threshold = 0, cancel = 0;       // +80, +88: nothing reads them
        f("m1_killScoreId", score), f("m1_innerSensorId", inner), f("m1_outerSensorId", outer), f("m1_noFlySensorId", noFly);
        f("m1_carDropSpeed", speed), f("m1_orientTime", turnTime), f("m1_carDropDelay", dropDelay);
        f("m1_cameraSnapDelay", cameraDelay), f("m1_holdCameraTime", holdCamera);
        f("m1_smokePid", smoke), f("m1_smokePosOffset", smokeAt), f("m1_dropSound", dropSound), f("m1_targetOffset", below);
        f("m1_distanceThreshold", threshold), f("m1_minMissDistance", nearEnough), f("m1_cancelTime", cancel);
        f("m1_snappedCameraOffset", cameraAt), f("m1_doCameraSnap", snap), f("m1_killOnComplete", wrecks), f("m1_killOnMissComplete", wrecksOnMiss);
        f("m1_removeFlightGear", endsFlight), f("m1_respawnDelay", returnDelay), f("m1_killMsgs", wrecked);
    }
};

bool there(const Weak<Pack>& pack) { return pack && pack->active; }

}  // namespace

void LongFall::runs(bool on) {  // 0xff550
    if (on) return;
    on_ = false;
    targets_.clear(), falls_.clear(), inner_.clear(), outer_.clear();
}

void LongFall::drop() {
    targets_.clear(), falls_.clear(), inner_.clear(), outer_.clear();
    Func::drop();
}

void LongFall::state(StateHash& h) const {
    Func::state(h);
    h.add(on_);
    for (const Fall& f : falls_) h.add(f.car), h.add(f.began), h.add(f.ends), h.add(f.to), h.add(f.from), h.add(f.dropped), h.add(f.done), h.add(f.wrecks);
    for (const V3& t : targets_) h.add(t);
}

void LongFall::receive(const Message& message, const Delivery& delivery) {  // 0xffe60
    if (message.kind == MessageKind::Spawned)
        world.after(0, {[](World&, Object* self, int) { static_cast<LongFall*>(self)->on_ |= !static_cast<LongFall*>(self)->packInactive; }, this, 0});  // 0xfe660
    Func::receive(message, delivery);
}

physics::Answer LongFall::contact(const physics::Contact& c) {
    const auto& s = static_cast<const Shared&>(*shared);
    Pack& other = *c.other->pack->owner;
    if (world.setup.rules.overdrive()) {  // PS2 0x2c0940: whatever is driven, and what hangs on it counts for it, but not a bullet or a walker on it
        Pack& top = *other.rootPack();
        if (!top.driven) return physics::Answer::Stop;
        const bool flying = s.noFly >= 0 && funcs::isSensor(s.noFly, c);
        if (flying && top.kind() == 8) {
            top.setDamage(5);
            return physics::Answer::Stop;
        }
        if (other.kind() == 8 || other.kind() == 9) return physics::Answer::Stop;
        if (flying) {
            take(top);
        } else if (const CanFly* fly = top.notes.find<CanFly>(); !fly || !fly->on) {
            if (funcs::isSensor(s.inner, c)) inner_.emplace_back(&top);
            if (funcs::isSensor(s.outer, c)) outer_.emplace_back(&top);
        }
        return physics::Answer::Stop;
    }
    if (!other.active || !other.shallBeActive || other.kind() != 6) return physics::Answer::Stop;
    if (s.noFly >= 0 && funcs::isSensor(s.noFly, c)) {
        take(other);
    } else if (const CanFly* fly = other.notes.find<CanFly>(); !fly || !fly->on) {
        if (funcs::isSensor(s.inner, c)) inner_.emplace_back(&other);
        if (funcs::isSensor(s.outer, c)) outer_.emplace_back(&other);
    }
    return physics::Answer::Stop;
}

void LongFall::step() {  // 0x100040
    if (!on_) return;
    for (const Weak<Pack>& car : outer_)
        if (car && std::none_of(inner_.begin(), inner_.end(), [&](const Weak<Pack>& in) { return in.get() == car.get(); })) take(*car);
    const auto& s = static_cast<const Shared&>(*shared);
    for (size_t i = falls_.size(); i-- > 0;) {  // 0xff640
        Fall& fall = falls_[i];
        if (!there(fall.car) || (fall.done && static_cast<double>(world.time()) - fall.ends > s.holdCamera)) {
            falls_.erase(falls_.begin() + static_cast<std::ptrdiff_t>(i));
        } else if (fall.done) {
            if (fall.camera) fall.camera->goTo(fall.camera->place.position, &fall.camera->lookAt, false, 2);
        } else {
            go(fall);
        }
    }
    inner_.clear(), outer_.clear();
}

// 0xfeaa0: straight below when no target is near enough
bool LongFall::target(const V3& from, V3& to) const {
    const auto& s = static_cast<const Shared&>(*shared);
    to = {s.below.x + from.x, s.below.y + from.y, s.below.z};  // so its z is a height in the arena
    f32 best = s.nearEnough;
    bool found = false;
    for (const V3& point : targets_) {
        const double x = point.x - from.x, y = point.y - from.y, way = std::sqrt(y * y + x * x);
        if (way <= best) best = way, to = point, found = true;
    }
    return found;
}

void LongFall::take(Pack& car) {  // 0xffca0
    const auto& s = static_cast<const Shared&>(*shared);
    const bool falls = std::any_of(falls_.begin(), falls_.end(), [&](const Fall& f) { return f.car.get() == &car; });
    if (falls && world.setup.rules.overdrive()) return;  // PS2 0x2c0480
    if (s.endsFlight) endFlight(car);
    Fall fall;
    fall.car = &car;
    fall.from = car.root().place().position;
    const bool found = target(fall.from, fall.to);
    fall.wrecks = s.wrecks || (!found && s.wrecksOnMiss);
    fall.camera = world.cameraOf(&car);
    fall.began = world.time();
    const double x = fall.to.x - fall.from.x, y = fall.to.y - fall.from.y;
    const f32 z = fall.to.z - fall.from.z;
    fall.ends = static_cast<float>(std::sqrt(y * y + x * x + z * z) / s.speed + s.dropDelay + s.turnTime + world.time());
    if (falls) return;
    falls_.push_back(fall);
    car.standAside(true);
}

void LongFall::go(Fall& fall) {  // 0xfeca0
    const auto& s = static_cast<const Shared&>(*shared);
    const Ref<Pack> car = fall.car.get();
    const float now = world.time();
    const double turned = static_cast<double>(fall.began) + s.turnTime, falls = turned + s.dropDelay;
    const auto turnedAt = static_cast<float>(turned), fallsAt = static_cast<float>(falls), seenAt = static_cast<float>(falls + s.cameraDelay);
    using Control = physics::CarControl;
    if (funcs::Car* its = funcs::carOf(*car)) its->takeOver(0.1f, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
    physics::Motion motion;
    const physics::Pose place = car->root().place();
    if (now < turnedAt) {
        const physics::Q4 upright = physics::bringZThenX({0, 0, 1}, physics::axisX(place.turn));
        const f32 part = (static_cast<double>(now) - fall.began) / (static_cast<double>(turnedAt) - fall.began);
        motion.angular = physics::axisAngle(physics::turnOver(place.turn, physics::between(place.turn, part, upright))) * (1.0 / static_cast<double>(world.stepLength()));
    } else if (now >= fallsAt) {
        V3 way = fall.to - place.position;
        physics::normalize(way);
        if (!fall.dropped) {
            fall.dropped = true;
            if (const auto* one = dynamic_cast<const Resource*>(s.dropSound.get())) world.hear(*this, {&one->data, place.position, {}});
            funcs::throwBatch(world, s.smoke, {fall.from + s.smokeAt, physics::bringZThenX(-way, physics::axisY(place.turn))}, {}, true);
        }
        motion.linear = way * static_cast<double>(s.speed);
        if (now >= fall.ends) {
            if (fall.wrecks) wreck(*car);
            fall.done = true;
            car->standAside(false);
        }
    }
    physics::jointOf(*car->root().body).steer(&motion.linear.x, 5);
    if (fall.camera) look(fall, *fall.camera, now < seenAt);
}

void LongFall::wreck(Pack& car) {
    auto& s = static_cast<Shared&>(*shared);
    Frame& root = car.root();
    const Delivery delivery{root.place(), root.speed(), nullptr, nullptr};
    world.send(s.wrecked, this, &pack()->rootPack()->root(), &delivery);
    Func* comment = pack()->find("dwKillCommentary", false);
    car.returnDelay = s.returnDelay;
    if (world.setup.rules.overdrive()) {  // HD 0x1046ec. A long fall always wrecks.
        const int points = s.score == 61 ? 10 : s.score == 40 || s.score == 45 ? 5 : 0;
        funcs::wound(car, {.points = points, .weapon = comment, .wreck = true});
    } else car.setDamage(5, nullptr, comment, funcs::points(s.score));
}

void LongFall::look(const Fall& fall, Camera& camera, bool still) const {
    const auto& s = static_cast<const Shared&>(*shared);
    const V3 from = camera.place.position;
    if (still) return camera.goTo(from, &camera.lookAt, false, 2);
    if (!s.snap) return camera.goTo(from, nullptr, false, 2);
    const V3 car = fall.car->root().place().position;
    V3 ahead = physics::axisX(camera.place.turn), side;
    ahead.z = 0;
    physics::normalize(ahead);
    side = physics::cross(ahead, V3{0, 0, 1});
    physics::normalize(side);
    V3 at{car.x, car.y, from.z};
    at.x = ahead.x * s.cameraAt.x + at.x, at.y = ahead.y * s.cameraAt.x + at.y;
    at.z = f32(ahead.z * s.cameraAt.x) + at.z;
    at.x = side.x * s.cameraAt.y + at.x, at.y = side.y * s.cameraAt.y + at.y;
    at.z = static_cast<double>(f32(side.z * s.cameraAt.y)) + at.z + s.cameraAt.z;
    const double x = at.x - from.x, y = at.y - from.y;
    const f32 z = at.z - from.z;
    if (y * y + x * x + z * z > 1.0) camera.goTo(at, &car, false, 2);
}

RERUN_FUNC(jh_LongFallSensor, Shared, LongFall);

}  // namespace rerun::world
