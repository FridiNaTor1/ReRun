// Throws a car back in an arc to the nearest place on a path (0x109b10, 0x1093d0): the mist under TR1, into which jh_LongFallSensor lets it fall.
#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/marks.h"
#include "funcs/moves.h"
#include "funcs/path_controller.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = 0;          // +34
    float seconds = 0;           // +38
    float holdCamera = 0;        // +3c
    float holdCar = 0;           // +40
    float height = 0;            // +44: of the arc
    V3 beside;                   // +48: the target, from the path
    bool onlyCars = false;       // +54
    bool passThrough = false;    // +55
    bool flies = false;          // +56: other sensors let it pass meanwhile
    float farthest = 0;          // +58: a path farther away is none
    bool endsFlight = false;     // +5c
    void load(Fields& f) override {
        f("m1_sensorId", sensor), f("m1_reboundTime", seconds), f("m1_resetCameraTime", holdCamera), f("m1_restoreControlTime", holdCar);
        f("m1_arcHeight", height), f("m1_targetOffset", beside), f("m1_onlyCars", onlyCars), f("m1_cancelCollisions", passThrough);
        f("m1_setCanFly", flies), f("m1_missDistance", farthest), f("m1_removeFlightGear", endsFlight);
    }
};

struct ControlledRebounder final : Func {
    using Func::Func;
    struct Thrown {
        Weak<Pack> pack;
        float began = 0;
        V3 from, to;
    };
    bool on = false;              // +14
    Weak<PathController> paths;   // +18
    std::vector<Thrown> thrown;   // +1c

    void drop() override { thrown.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on);
        for (const Thrown& t : thrown) h.add(t.pack), h.add(t.began), h.add(t.from), h.add(t.to);
    }

    void packActive(bool active) override {  // 0x108fe0
        if (!active) on = false;
        else world.after(0.5f, {[](World&, Object* self, int) { static_cast<ControlledRebounder*>(self)->begin(); }, this, 0});
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0x108d70
        const auto& s = static_cast<const Shared&>(*shared);
        if (!on || !funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        const physics::Answer answer = s.passThrough ? physics::Answer::Ignore : physics::Answer::Go;
        Pack& other = *c.other->pack->owner;
        if (other.rootPack() != &other || (s.onlyCars && other.kind() != 6)) return answer;
        take(other);
        Func::contact(c);
        return answer;
    }

    void step() override {  // 0x1093d0
        if (!on) return;
        for (size_t i = thrown.size(); i-- > 0;)
            if (!thrown[i].pack || !thrown[i].pack->active || !go(thrown[i])) thrown.erase(thrown.begin() + static_cast<std::ptrdiff_t>(i));
    }

private:
    void begin() {  // 0x108f80
        if (packInactive) return;
        on = true;
        paths = dynamic_cast<PathController*>(pack()->find("jh_PathController", false));
        if (paths) paths->kind = 4;
    }

    void take(Pack& other) {
        const auto& s = static_cast<const Shared&>(*shared);
        if (std::any_of(thrown.begin(), thrown.end(), [&](const Thrown& t) { return t.pack.get() == &other; })) return;
        if (s.endsFlight) endFlight(other);
        const V3 from = other.root().place().position;
        const V3 to = paths->nearest(from).place.position + s.beside;
        const double x = static_cast<double>(to.x) - from.x, y = static_cast<double>(to.y) - from.y;
        if (static_cast<double>(s.farthest) * s.farthest < y * y + x * x) {
            other.setDamage(5);
            return;
        }
        thrown.push_back({&other, world.time(), from, to});
        if (s.flies) other.notes.get<CanFly>().on = true;
    }

    // First straight up, to the height of the target if that is higher, then in half a wave over to it. False when it is there
    bool go(const Thrown& t) {
        const auto& s = static_cast<const Shared&>(*shared);
        Pack& other = *t.pack;
        if (s.flies) other.notes.get<CanFly>().on = true;
        const double since = static_cast<double>(world.time()) - t.began;
        using Control = physics::CarControl;
        if (since < s.holdCar)
            if (funcs::Car* car = funcs::carOf(other)) car->takeOver(world.stepLength(), 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer | Control::kEndsOnGround);
        const f32 whole = since / s.seconds;
        const f32 part = std::clamp(static_cast<double>(whole), 0.0, 1.0);
        const f32 up = t.to.z - t.from.z;
        const double x = static_cast<double>(t.to.x) - t.from.x, y = static_cast<double>(t.to.y) - t.from.y;
        const f32 flat = std::sqrt(x * x + y * y);
        V3 way{x, y, 0};
        physics::normalize(way);
        const double height = s.height;
        const f32 curve = std::sqrt((static_cast<double>(flat) * flat * 0.25 + height * height) * 0.5) * kPi;
        const f32 speed = (static_cast<double>(up) + curve) / s.seconds;
        const f32 turns = (s.seconds - static_cast<double>(curve) / speed) / s.seconds;
        double rise, across = 0;
        if (part <= turns) {
            rise = static_cast<double>(up) * speed / (static_cast<double>(speed) * s.seconds - curve);
        } else {
            const f32 one = 1.0 / static_cast<double>(curve);
            rise = physics::cosine((static_cast<double>(part) - turns) / (1.0 - static_cast<double>(turns)) * kPi) * height * one * speed * kPi;
            across = static_cast<double>(one) * speed * flat;
        }
        // The sign of a zero is kept as it comes out there: straight up times the rise, and the way over
        const f32 none = 0.0 * rise, sideX = way.x * across, sideY = way.y * across, sideZ = way.z * across;
        physics::Motion motion;
        motion.linear = {static_cast<double>(none) + sideX, static_cast<double>(none) + sideY, (up < 0 ? -rise : rise) + sideZ};
        physics::jointOf(*other.root().body).steer(&motion.linear.x, 5);
        if (f32(since) < s.holdCamera)
            if (Camera* camera = world.cameraOf(&other)) camera->goTo(camera->place.position, nullptr, false, 2);
        if (whole < 1) return true;
        if (s.flies) other.notes.get<CanFly>().on = false;
        return false;
    }
    static constexpr double kPi = 3.14159274101257324;
};

}  // namespace

RERUN_FUNC(jh_ControlledRebounder, Shared, ControlledRebounder);

}  // namespace rerun::world
