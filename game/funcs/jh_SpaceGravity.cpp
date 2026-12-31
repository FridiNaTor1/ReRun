// The planet of the first arena in space: draws in every car that leaves the ring around it. Who gets as far as its surface dents it and is thrown
// back: along the paths of its pack when it came down on the flat side, else to where it came from. A car that flies is only turned back
#include <algorithm>
#include <array>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/moves.h"
#include "funcs/path_controller.h"
#include "funcs/pull.h"
#include "physics/constraints.h"
#include "physics/number.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

constexpr float kDegree = 0.017453292f;  // 0x27d020
constexpr float kTurn = 6.2831855f;      // 0x27afac

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float surface = 0;                    // +34: of the planet
    float cameraStays = 0;                // +38: nearer than this a car's camera does not follow it
    float backAngle = 0;                  // +3c: degrees
    float nearest = 0, farthest = 0;      // +40, +44: the ring where nothing happens
    float lowest = 0, highest = 0;        // +48, +4c
    float above = 0;                      // +50: the point that draws in what is outside the ring
    float pull = 0;                       // +54
    float backSpeed = 0;                  // +58
    float depth = 0;                      // +5c: how far one gets in
    float backTo = 0;                     // +60: how far from the middle
    float dentTime = 0, dentRate = 0;     // +64, +68: seconds, swings in a second
    float dentUntil = 0;                  // +6c: as near to the surface as this one still dents it on the way back
    V3 slows, slowsTurning;               // +70, +7c
    Ref<Object> sound;                    // +88
    void load(Fields& f) override {
        f("m1_planetRadius", surface), f("m1_cameraStopRadius", cameraStays), f("m1_bounceBackAngle", backAngle), f("m1_minRadius", nearest);
        f("m1_maxRadius", farthest), f("m1_minHeight", lowest), f("m1_maxHeight", highest), f("m1_centerOfMassOffset", above);
        f("m1_acceleration", pull), f("m1_returnSpeed", backSpeed), f("m1_flexDistance", depth), f("m1_normalBounceRadius", backTo);
        f("m1_ffdDecayTime", dentTime), f("m1_ffdFrequency", dentRate), f("m1_ffdReturnDistance", dentUntil), f("m1_linDamping", slows);
        f("m1_angDamping", slowsTurning), f("m1_bounceSound", sound);
    }
};

constexpr physics::SoftForm kBall{0, physics::SoftForm::RoundBlock};

V3 direction(V3 way) {
    physics::normalize(way);
    return way;
}

struct SpaceGravity final : Func {
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void receive(const Message& message, const Delivery& delivery) override {  // 0xc42e0
        if (message.kind == MessageKind::Spawned) world.after(0, {&start, this, 0});
        Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {
        const Pack& other = *c.other->pack->owner->rootPack();
        return other.kind() == 6 && !flies(other) ? physics::Answer::Stop : physics::Answer::Go;
    }
    void packActive(bool) override {  // 0xc4390
        if (!pack()->active) forget();
    }
    void linksChanged() override { packActive(false); }
    void drop() override { forget(), way_ = {}, Func::drop(); }

    void step() override {  // 0xc48e0
        if (!ready_) return;
        for (size_t i = 0; i < cars_.size(); i++)
            if (Pack* car = cars_[i].get()) reach(*car);
        for (size_t i = bounces_.size(); i-- > 0;)
            if (!bounce(bounces_[i])) bounces_.erase(bounces_.begin() + static_cast<std::ptrdiff_t>(i));
        swing();
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(low_), h.add(high_), h.add(way_);
        for (const Dent& d : dents_) h.add(d.by), h.add(d.since), h.add(d.way);
        for (const Bounce& b : bounces_) h.add(b.car), h.add(b.inwards), h.add(b.flat), h.add(b.since), h.add(b.until), h.add(b.speed), h.add(b.touch);
        for (const Bounce& b : bounces_) h.add(b.from), h.add(b.to);
        for (const Weak<Pack>& car : cars_) h.add(car);
    }

private:
    struct Dent {       // one of the 27 points of the planet's soft body
        V3 way;         // +20: how far it was pushed
        float since = 0;  // +164: 0: it was not
        Weak<Pack> by;  // +1d0
    };
    struct Bounce {  // 0x58 bytes
        Weak<Pack> car;
        bool inwards = true;           // +4
        bool flat = false;             // +5: came down no steeper than `backAngle` over the plane of the ring
        float since = 0, until = 0;    // +8, +c
        physics::Pose from, to;        // +10, +2c
        float speed = 0;               // +48
        V3 touch;                      // +4c: where on the surface
    };

    static bool flies(const Pack& car) {
        const CanFly* note = car.notes.find<CanFly>();
        return note && note->on;
    }

    static void start(World& world, Object* object, int) {  // 0xc3c00
        auto& self = *static_cast<SpaceGravity*>(object);
        if (self.packInactive) return;
        self.ready_ = true;
        if (Func* way = self.pack()->find("jh_PathController", false)) self.way_ = dynamic_cast<PathController*>(way);
        self.dents_ = {};
        for (const Ref<Pack>& pack : world.active)
            if (pack->kind() == 6) self.cars_.push_back(pack.get());
        const Shared& s = self.data();
        self.low_ = static_cast<float>(physics::arcTangent(static_cast<double>(s.highest) - s.above, s.nearest));
        self.high_ = std::abs(static_cast<float>(physics::arcTangent(static_cast<double>(s.lowest) - s.above, s.nearest)));
    }
    void forget() {  // 0xc3d50
        ready_ = false;
        bounces_.clear(), cars_.clear();
    }

    void reach(Pack& car) {
        const Shared& s = data();
        physics::Frame& root = *car.root().body;
        const V3 at = root.pose.position, middle = worldPoint();
        const f32 y = at.y - middle.y, xx = (at.x - middle.x) * (at.x - middle.x);
        const double z = at.z - middle.z;
        const f32 far = std::sqrt(y * y + z * z + xx);
        const bool wings = flies(car);
        if (!wings && far <= s.cameraStays)
            if (Camera* camera = world.cameraOf(&car)) camera->goTo(camera->place.position, nullptr, false, 2);
        for (const Bounce& b : bounces_)
            if (b.car == &car) return;
        if (far <= s.surface) begin(car);
        if (wings) return;
        const f32 beside = std::sqrt(y * y + xx), height = z;
        if (beside <= s.farthest && beside >= s.nearest && height <= s.highest && height >= s.lowest) return;

        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(car))
            its->takeOver(0.05f, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        funcs::dampen(*world.space, root, s.slows, s.slowsTurning);
        // The angle at which the car stands over the plane of the ring, as seen from the upper point; outside the ring's own two angles, or not beyond
        // its outer edge, the planet itself pulls
        const V3 upper{middle.x, middle.y, middle.z + s.above};
        const V3 way = direction(at - upper), level = direction({way.x, way.y, 0});
        const f32 along = level.z * way.z + level.x * way.x + level.y * way.y;
        const double angle = physics::arcCosine(along < 1.0 ? along > -1.0 ? static_cast<double>(along) : -1.0 : 1.0);
        const bool top = angle >= low_ && angle <= high_ && beside > s.farthest;
        draw(root, top ? upper : middle);
    }

    void draw(physics::Frame& root, const V3& to) {  // 0xc3060, 0xc2f50
        const V3 way = direction(to - root.pose.position), gravity = world.gravity();
        const double pull = data().pull;
        const f32 y = way.y * pull, z = way.z * pull;
        const V3 all{-gravity.x + way.x * pull, -gravity.y + y, -gravity.z + z};
        world.space->push(root, {all * physics::wholeBody(root).bundledMass, {}});
    }

    void begin(Pack& car) {  // 0xc4570
        endFlight(car);
        const Shared& s = data();
        const physics::Frame& root = *car.root().body;
        const V3 way = direction(root.pose.position - worldPoint()), v = root.speed.linear;
        Bounce b;
        b.car = &car;
        b.from = b.to = root.pose;
        b.speed = static_cast<float>(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
        if (world.setup.rules.overdrive()) b.speed = std::max(b.speed, 0.125f);  // PS2 0x310ef0
        const f32 x = -way.x * s.depth;
        b.to.position = {x + b.from.position.x, -way.y * s.depth + b.from.position.y, -way.z * s.depth + b.from.position.z};
        b.since = world.time();
        b.until = end(b);
        b.touch = way * static_cast<double>(s.surface);
        const V3 axis = physics::axisZ(worldPlace().turn);
        b.flat = std::abs(axis.y * way.y + axis.z * way.z + way.x * axis.x) <= physics::sine(static_cast<double>(f32(static_cast<double>(s.backAngle) * kDegree)));
        bounces_.push_back(b);
        const Camera* camera = world.cameraOf(&car);
        if (const auto* sound = as<Resource>(s.sound.get())) world.hear(*this, {&sound->data, camera ? camera->place.position : root.pose.position, {}});
    }
    static float end(const Bounce& b) {
        const double x = b.to.position.x - b.from.position.x, y = b.to.position.y - b.from.position.y;
        const f32 z = b.to.position.z - b.from.position.z;
        return static_cast<float>(std::sqrt(x * x + y * y + z * z) / b.speed + b.since);
    }

    bool bounce(Bounce& b) {  // 0xc3de0; false: it is over
        Pack* car = b.car.get();
        if (!car || !car->active) return false;
        const Shared& s = data();
        physics::Frame& root = *car->root().body;
        const double length = static_cast<double>(b.until) - b.since;
        const f32 part = (static_cast<double>(world.time()) - b.since) / length;
        const V3 way = direction(b.to.position - b.from.position), turn = physics::axisAngle(physics::turnOver(b.from.turn, b.to.turn));
        const physics::Motion speed{way * static_cast<double>(b.speed), turn * length};
        physics::jointOf(root).steer(&speed.linear.x, 9);
        if (!b.inwards) {
            const V3 at = root.pose.position, middle = worldPoint();
            const double x = at.x - middle.x, y = at.y - middle.y;
            const f32 z = at.z - middle.z;
            if (std::sqrt(x * x + y * y + z * z) < static_cast<double>(s.dentUntil) + s.surface) dent(*car, b.touch);
            if (!(part >= 1.0)) return true;
            funcs::dampen(*world.space, root, {10000, 10000, 10000}, {10000, 10000, 10000});  // 0x10b820
            return false;
        }
        dent(*car, b.touch);
        if (!(part >= 1.0)) return true;
        b.inwards = false;
        b.from = root.pose;
        b.since = world.time();
        b.speed = s.backSpeed;
        if (b.flat && way_ && way_->acts()) {
            b.to = way_->nearest(b.from.position).place;
            b.until = end(b);
            return true;
        }
        const V3 middle = worldPoint();
        f32 angle = static_cast<double>(s.backAngle) * kDegree;
        if (b.from.position.z < middle.z) angle = -angle;
        const f32 flat = physics::cosine(static_cast<double>(angle)), up = physics::sine(static_cast<double>(angle));
        V3 out = b.from.position - middle;
        physics::normalizeFlat(out);
        out = {out.x * flat * s.backTo, out.y * flat * s.backTo, up * s.backTo};
        b.to = {out + middle, b.from.turn};
        b.until = static_cast<float>(static_cast<double>(s.backTo) / b.speed + b.since);
        return true;
    }

    // What is left of a dent, 1 to 0. 0xc2e60
    double left(float since) const {
        const double passed = static_cast<double>(world.time()) - since;
        const f32 rest = 1.0 - passed / data().dentTime;
        if (rest < 0) return 0;
        return (physics::cosine(passed * data().dentRate * kTurn) + 1.0) * 0.5 * rest * rest;
    }

    physics::SoftBody* ground() const {  // 0x1a5440, 0x19add0
        physics::Frame* top = frame->body;
        while (top->parent) top = top->parent;
        return world.space->softBodies().bend(*top);
    }

    void dent(Pack& car, const V3& touch) {  // 0xc3300: the surface goes with the car
        const V3 half = funcs::boxAtRest(car).half, at = car.root().place().position;
        const double length = std::sqrt(half.x * half.x + half.y * half.y + half.z * half.z);
        const f32 size = length + length;
        const V3 in = direction(worldPoint() - at) * size;
        physics::SoftBody* body = ground();
        if (!body) return;
        const physics::SoftPoints rest = body->rest(kBall);
        const physics::SoftPoints to = body->shape->convert(body->toPut(physics::pointBack(body->frame.pose, touch), in + at), kBall, false);
        for (size_t i = 0; i < dents_.size(); i++) {
            Dent& d = dents_[i];
            const V3 way = to.at[i] - rest.at[i];
            if (!(d.by == &car) && way.x * way.x + way.y * way.y + way.z * way.z < (d.way.x * d.way.x + d.way.y * d.way.y + d.way.z * d.way.z) * left(d.since)) continue;
            d.way = way, d.since = world.time(), d.by = &car;
        }
    }

    void swing() {  // 0xc35f0
        physics::SoftBody* body = ground();
        if (!body) return;
        funcs::spring(*body, {5000, 1});
        physics::SoftPoints by{kBall, std::vector<V3>(dents_.size())};
        for (size_t i = 0; i < dents_.size(); i++) {
            Dent& d = dents_[i];
            if (!(d.since > 0)) continue;
            if (static_cast<double>(world.time()) - d.since < data().dentTime) by.at[i] = d.way * left(d.since);
            else d = {};
        }
        body->push(by, body->spring.way / (world.space->softBodies().time.rate - body->spring.speed));
    }

    bool ready_ = false;                // +14
    float low_ = 0, high_ = 0;          // +18, +1c
    std::array<Dent, 27> dents_;
    Weak<PathController> way_;          // +23c
    std::vector<Bounce> bounces_;       // +240
    std::vector<Weak<Pack>> cars_;      // +244: those that were there at the start
};

}  // namespace
RERUN_FUNC(jh_SpaceGravity, Shared, SpaceGravity);
}  // namespace rerun::world
