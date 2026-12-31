// Rocks follow tested lines. The Xbox checks a widening cone for cars, Overdrive a cylinder for driven packs.
#include <algorithm>
#include <cmath>
#include <ranges>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/points.h"
#include "funcs/pull.h"
#include "funcs/sight.h"
#include "funcs/car.h"
#include "funcs/walker.h"
#include "funcs/weapon.h"
#include "funcs/whose.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string rock;                     // +34
    float every = 0;                      // +3c
    int32_t count = 0;                    // +40: of rocks each time
    int32_t sensor = 0, score = 0;        // +44, +48
    float lasts = 0;                      // +4c
    float speed = 0, speedSpread = 0;     // +50, +54
    V3 turning, turningSpread;            // +58, +64
    float radius = 0, length = 0, farRadius = 0;  // +70, +74, +78
    MessageList begins, ends;             // +7c, +84
    float between = 0;                    // +8c: the lines
    float shaking = 0;                    // +90
    V3 rumble;                            // +94: strong, weak, seconds
    void load(Fields& f) override {
        f("m1_meteorPid", rock), f("m1_meteorSpawnRate", every), f("m1_meteorSpawnCount", count), f("m1_killSensorId", sensor);
        f("m1_killScoreId", score), f("m1_onTime", lasts), f("m1_meteorSpeed", speed), f("m1_meteorSpeedOffset", speedSpread);
        f("m1_meteorAngSpeed", turning), f("m1_meteorAngSpeedOffset", turningSpread), f("m1_startRadius", radius), f("m1_distance", length);
        f("m1_endRadius", farRadius), f("m1_startMsgs", begins), f("m1_endMsgs", ends), f("m1_gridSpacing", between);
        f("m1_ffdShakeFactor", shaking), f("m1_killRumble", rumble);
    }
};

struct MeteorShower final : Func {
    using Func::Func;
    Shared& data() const { return static_cast<Shared&>(*shared); }

    void packActive(bool active) override {  // 0xc6160
        if (active) {
            world.after(0, {&prepare, this, 0});
        } else {
            ready_ = false;
            world.forget(this, &end);
        }
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0xc52e0
        if (message.kind == MessageKind::Command) {
            if (!ready_ || on_) return;
            if (static_cast<const Command&>(message).command == 0) {
                by_ = funcs::whoseIs(*delivery.from->pack);
                touched_.clear();
                on_ = true;  // 0xc5270
                world.send(data().begins, this, frame.get());
                world.after(data().lasts, {&end, this, 0});
            }
        }
        Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {
        if (world.setup.rules.overdrive()) return physics::Answer::Go;
        if (!ready_ || !funcs::sensorHears(data().sensor, c)) return physics::Answer::Go;
        if (on_) wreck(*c.other->pack->owner);
        return physics::Answer::Ignore;
    }
    void step() override {  // 0xc5900
        if (world.setup.rules.overdrive()) {
            if (!ready_ || !on_) return;
            shake();
            if (world.beat.pulse()) shoot();  // HD 0x1469f0, PAL 0x30e970
            if (world.stepCount() & 1) laterLook();
            return;
        }
        if (!ready_ || !on_) return;
        shake();
        if (static_cast<double>(world.time()) - last_ >= data().every) shoot();
        look();
    }
    void drop() override { by_ = {}, commentary_ = {}, cars_.clear(), touched_.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(on_), h.add(last_), h.add(by_), h.add(commentary_), h.add(way_);
        for (const Line& line : lines_) h.add(line.from), h.add(line.way), h.add(line.length);
        for (const Weak<Pack>& car : cars_) h.add(car);
        if (world.setup.rules.overdrive())
            for (const auto& car : touched_) h.add(car);
    }

private:
    struct Line {  // 0x28 bytes; its end (+c) is not looked at again
        V3 from;
        V3 way;      // +18
        f32 length;  // +24
    };

    static void prepare(World& world, Object* object, int) {  // 0xc5b20
        auto& self = *static_cast<MeteorShower*>(object);
        if (self.packInactive) return;
        self.ready_ = true, self.on_ = false, self.last_ = 0;
        self.commentary_ = self.pack()->find("dwKillCommentary", false);
        self.cars_.clear();
        if (!world.setup.rules.overdrive())
            for (const Ref<Pack>& pack : world.active)
                if (pack->kind() == 6) self.cars_.push_back(pack.get());
        self.lines_.clear();
        const Shared& s = self.data();
        const f32 square = static_cast<double>(s.radius) * s.radius, wider = static_cast<double>(s.farRadius) / s.radius;
        for (f32 y = -s.radius; y < s.radius; y += s.between)
            for (f32 z = -s.radius; z < s.radius; z += s.between)
                if (const f32 yy = y * y; z * z + yy <= square) self.lines_.push_back(self.line(y, z, wider));
    }
    Line line(double y, double z, double wider) const {
        const physics::Pose place = worldPlace();
        const V3 &middle = place.position, ax = physics::axisX(place.turn), ay = physics::axisY(place.turn), az = physics::axisZ(place.turn);
        const V3 up = ay * y, side = az * z, on = ax * static_cast<double>(data().length);
        const f32 height = up.z + middle.z;
        const V3 from{up.x + middle.x + side.x, up.y + middle.y + side.y, height + side.z};
        // The same place of the wide circle. Each number rounds in other places
        const f32 upZ = ay.z * wider, sideZ = az.z * wider;
        const V3 farUp{ay.x * wider * y, ay.y * wider * y, upZ * y}, farSide{az.x * wider * z, az.y * wider * z, sideZ * z};
        const f32 x = on.x + middle.x + farUp.x, h = on.z + middle.z;
        const double farZ = h + farUp.z + farSide.z;
        V3 to{x + farSide.x, on.y + middle.y + farUp.y + farSide.y, farZ};
        Line out{from, {to.x - from.x, to.y - from.y, farZ - from.z}, {}};
        physics::normalize(out.way);
        physics::Ray ray{from, out.way, data().length};
        ray.meets = {false, false, false, true};
        ray.without = pack()->body.get();
        physics::RayHit hit;
        if (world.space->ray(ray, hit)) to = hit.point;
        const double dx = to.x - from.x, dy = to.y - from.y;
        const f32 dz = to.z - from.z;
        out.length = std::sqrt(dx * dx + dy * dy + dz * dz);
        return out;
    }

    static void end(World& world, Object* object, int) {  // 0xc5110
        auto& self = *static_cast<MeteorShower*>(object);
        if (self.packInactive) return;
        self.on_ = false;
        world.send(self.data().ends, &self, self.frame.get());
    }

    void shake() {  // 0xc4f50
        physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
        if (!body) return;
        funcs::spring(*body, {1000, 0.1f});
        if (world.stepCount() & 1) {
            const auto any = [this] { return f32(static_cast<double>(world.random.next()) * data().shaking * 3.051851e-05f); };
            way_.x = any(), way_.y = any(), way_.z = any();
        } else {
            way_ = -way_;
        }
        body->push({{0, physics::SoftForm::Straight}, std::vector<V3>(4, way_)},
                   body->spring.way / (world.space->softBodies().time.rate - body->spring.speed));
    }

    void shoot() {  // 0xc5460
        const Shared& s = data();
        if (!world.setup.rules.overdrive()) last_ = world.time();
        for (int i = 0; i < s.count && !lines_.empty(); i++) {
            const auto count = static_cast<int>(lines_.size());
            const Line& line = lines_[static_cast<size_t>(
                std::min(funcs::whole(world, static_cast<double>(world.random.next()) * count * 3.051851e-05f), count - 1))];
            const double exact = funcs::aside(world.random) * s.speedSpread + s.speed;
            const f32 fast = exact;
            const V3 turning = funcs::aside(world.random, V3(), s.turningSpread) + s.turning;
            const physics::Motion flies{{line.way.x * fast, line.way.y * fast, line.way.z * exact}, turning};
            if (world.setup.rules.overdrive()) {  // PS2 0x30eef0: to look at only
                if (const pita::Pack* mesh = world.meshOf(s.rock)) world.bursts.debris(world, *mesh, {line.from, {}}, flies, line.length / exact);
                continue;
            }
            const Ref<Pack> rock = funcs::throwBatch(world, s.rock, {line.from, {}}, flies);
            if (!rock) continue;
            world.after(static_cast<float>(line.length / fast), {[](World&, Object* it, int) {  // 0xc4e10
                                                                     auto& own = *static_cast<Pack*>(it);
                                                                     if (own.active) own.setDamage(5);
                                                                 }, rock.get(), 0});
        }
    }

    // HD 0x1460c8, PS2 0x30eb80. Check one driven pack every other
    // step. A repeated hit still throws the car but costs no life.
    void laterLook() {
        // HD 0x2582c8 tests shared +3e bit 0. Removal at 0x3fa314
        // preserves activation order, so the active roots give the same list.
        auto driven = world.active | std::views::filter([](const auto& p) { return p->shared->toyed; });
        const auto count = std::ranges::distance(driven);
        if (!count) return;
        Pack& target = **std::ranges::next(driven.begin(), (world.stepCount() >> 1) % count);
        const auto place = worldPlace();
        const V3 position = target.root().place().position;
        const V3 at = physics::pointBack(place, position);
        if (at.x < 0 || at.x > data().length || at.y * at.y + at.z * at.z > 16) return;
        V3 direction = position - place.position;
        direction.z = 0;
        physics::normalize(direction);
        funcs::throwOver(target, direction, 0.5, 0.5);
        const bool first = std::none_of(touched_.begin(), touched_.end(), [&](const auto& hit) { return hit.get() == &target; });
        if (first) touched_.push_back(&target);
        funcs::impact(target, {first ? 0x1.999998p-3 : 0, 5, by_.get(), commentary_.get()}, -world.up(), 1, 1);
    }

    void look() {  // 0xc56f0: at one car in each step
        if (cars_.empty()) return;
        Pack* car = cars_[world.stepCount() % cars_.size()].get();
        if (!car || !car->active) return;
        const Shared& s = data();
        const V3 at = physics::pointBack(worldPlace(), car->root().place().position);
        if (at.x < 0 || at.x > s.length) return;
        const double wide = at.x / s.length * (static_cast<double>(s.farRadius) + s.radius) + s.radius;  // wider than the lines reach
        if (wide * wide < at.y * at.y + at.z * at.z || !funcs::inSight(world, worldPoint(), *car)) return;
        world.shakePad(car, s.rumble.x.value(), s.rumble.y.value(), s.rumble.z.value(), 9);
        wreck(*car);
    }
    void wreck(Pack& pack) const {
        if (funcs::shielded(pack)) return;
        if (pack.kind() == 6)
            if (auto* custom = dynamic_cast<funcs::CustomCar*>(pack.find("dp_CustomCar", false))) custom->crushed();  // 0xaf680
        pack.setDamage(5, by_.get(), commentary_.get(), funcs::pointsFor(data().score));
    }

    bool ready_ = false, on_ = false;  // +14, +15
    float last_ = 0;                   // +18
    std::vector<Line> lines_;          // +1c
    Weak<Pack> by_;                    // +20: who has set it off
    Weak<Func> commentary_;            // +24
    std::vector<Weak<Pack>> cars_;     // +28
    std::vector<Weak<Pack>> touched_;  // HD +50
    V3 way_;                           // +2c: which way it shakes
};

}  // namespace
RERUN_FUNC(jh_MeteorShower, Shared, MeteorShower);
}  // namespace rerun::world
