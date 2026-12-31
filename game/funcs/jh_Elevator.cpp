// JG1's hollow trees (0x1070a0): a car that drives into one end is pulled in, carried to the other end and pushed out of it.
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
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
    struct End {
        int32_t sensor = 0;
        V3 at, way;
    };
    float rides = 0, pulled = 0;    // +34, +38: seconds
    float pushed = 0;               // +3c: so far out of the end
    float slowest = 0, fastest = 0; // +40, +44: when it is let go
    float keepsOut = 0;             // +48
    bool cameraOnCar = false;       // +4c
    V3 camera;                      // +50
    std::array<End, 2> ends;        // +5c, +78
    MessageList pull, up, down, push, eject;  // +94 to +b4
    void load(Fields& f) override {
        f("m1_elevatingTime", rides), f("m1_pullPushTime", pulled), f("m1_pushDistance", pushed), f("m1_minInVelocity", slowest), f("m1_maxInVelocity", fastest);
        f("m1_denyReentryTime", keepsOut), f("m1_cameraLocalToCar", cameraOnCar), f("m1_cameraLc", camera);
        f("m1_access1SensorId", ends[0].sensor), f("m1_access1Position", ends[0].at), f("m1_access1Orientation", ends[0].way);
        f("m1_access2SensorId", ends[1].sensor), f("m1_access2Position", ends[1].at), f("m1_access2Orientation", ends[1].way);
        f("m1_startPullMsgs", pull), f("m1_startElevate12Msgs", up), f("m1_startElevate21Msgs", down), f("m1_startPushMsgs", push), f("m1_ejectMsgs", eject);
    }
};

struct Elevator final : Func {
    using Func::Func;
    enum class Does : uint32_t { Pulls = 1, Rides, Pushes };
    struct Ride {
        Weak<Pack> car;
        size_t end = 0;             // +4: where it came in (there 1 or 2)
        Does does = Does::Pulls;    // +8
        float since = 0, time = 0;  // +c, +10
        physics::Pose from, to;     // +14, +30
        float speed = 0;            // +4c
    };
    struct KeptOut {
        Weak<Pack> car;
        float since = 0, time = 0;
    };
    bool on = false;               // +34
    std::vector<Ride> rides;       // +38
    std::vector<KeptOut> keptOut;  // +3c

    void load(Fields& f) override {
        MessageList list;  // +14 to +2c: never sent
        f("m0_startPullMsgs", list), f("m0_startElevate12Msgs", list), f("m0_startPushMsgs", list), f("m0_ejectMsgs", list);
    }
    void drop() override { rides.clear(), keptOut.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on);
        for (const Ride& r : rides)
            h.add(r.car), h.add(static_cast<uint32_t>(r.end)), h.add(static_cast<uint32_t>(r.does)), h.add(r.since), h.add(r.time), h.add(r.from), h.add(r.to), h.add(r.speed);
        for (const KeptOut& k : keptOut) h.add(k.car), h.add(k.since), h.add(k.time);
    }

    // Whoever rides then stays as it is, touching nothing: 0x106540
    void packActive(bool active) override {
        if (!active) on = false, rides.clear();
    }
    void linksChanged() override {
        if (!pack()->active) on = false, rides.clear();
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned)
            world.after(0, {[](World&, Object* self, int) { static_cast<Elevator*>(self)->on |= !static_cast<Elevator*>(self)->packInactive; }, this, 0});  // 0x105ad0
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const Shared& s = data();
        const int32_t first = s.ends[0].sensor, second = s.ends[1].sensor;
        if (first >= 0 && !funcs::isSensor(first, c) && second >= 0 && !funcs::isSensor(second, c)) return physics::Answer::Go;
        Pack& car = *c.other->pack->owner;
        if (car.kind() != 6) return Func::contact(c);
        if (std::any_of(keptOut.begin(), keptOut.end(), [&](const KeptOut& k) { return k.car.get() == &car; })) return physics::Answer::Go;
        if (std::any_of(rides.begin(), rides.end(), [&](const Ride& r) { return r.car.get() == &car; })) return physics::Answer::Ignore;
        Ride ride;
        ride.car = &car;
        const V3 speed = car.root().speed().linear;
        const double fast = std::sqrt(static_cast<double>(speed.z) * speed.z + static_cast<double>(speed.y) * speed.y + static_cast<double>(speed.x) * speed.x);
        const double most = s.fastest <= fast ? static_cast<double>(s.fastest) : fast;
        ride.speed = s.slowest < most ? static_cast<float>(most) : s.slowest;
        ride.end = funcs::isSensor(first, c) ? 0 : 1;
        begin(ride, Does::Pulls, s.pulled, s.ends[ride.end].at);
        world.send(static_cast<Shared&>(*shared).pull, this, &car.root());
        rides.push_back(ride);
        car.standAside(true);  // 0x105c40
        car.setDamage(2);
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(car)) its->takeOver(1e6, 2, kHelpless | Control::kSilent);
        Func::contact(c);
        return physics::Answer::Ignore;
    }

    void step() override {
        if (!on) return;
        for (size_t i = keptOut.size(); i-- > 0;)  // 0xbf240
            if (keptOut[i].time <= static_cast<double>(world.time()) - keptOut[i].since) keptOut.erase(keptOut.begin() + static_cast<std::ptrdiff_t>(i));
        for (size_t i = rides.size(); i-- > 0;) {
            const Ref<Pack> car = rides[i].car.get();
            if (car && !go(rides[i], *car)) continue;
            rides.erase(rides.begin() + static_cast<std::ptrdiff_t>(i));
            if (!car) continue;
            car->standAside(false);  // 0x105ca0
            car->setDamage(0);
            if (Camera* camera = world.cameraOf(car.get())) camera->standStillFor(0.5f, 1);
            if (funcs::Car* its = funcs::carOf(*car)) its->takeOver(0.5, 2, kHelpless);
        }
    }

private:
    static constexpr uint8_t kHelpless = physics::CarControl::kStiff | physics::CarControl::kDisableDriving | physics::CarControl::kDisableStickiness | physics::CarControl::kDisableFlightStabilizer;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void begin(Ride& ride, Does does, float time, const V3& to) {  // 0x105d70; `to` in the function's own place
        ride.does = does, ride.time = time, ride.since = world.time();
        ride.from = ride.car->root().place();
        ride.to = {point(worldPlace(), to), ride.from.turn};
    }

    bool go(Ride& ride, Pack& car) {  // 0x106ed0: true when it is out
        const f32 all = (static_cast<double>(world.time()) - ride.since) / ride.time;
        const f32 part = all < 1 ? all > 0 ? static_cast<double>(all) : 0.0 : 1.0;
        const V3 &a = ride.from.position, &b = ride.to.position;
        const f32 x = (static_cast<double>(b.x) - a.x) * part, y = (static_cast<double>(b.y) - a.y) * part, high = static_cast<double>(b.z) - a.z;
        car.setPlace({{static_cast<double>(x) + a.x, static_cast<double>(y) + a.y, static_cast<double>(high) * part + a.z}, physics::between(ride.from.turn, part, ride.to.turn)});
        if (Camera* camera = world.cameraOf(&car))  // 0x105b80
            camera->goTo(point(data().cameraOnCar ? car.root().place() : worldPlace(), data().camera), nullptr, false, 1);
        if (part < 1) return false;
        auto& s = static_cast<Shared&>(*shared);
        const Shared::End& out = s.ends[1 - ride.end];
        switch (ride.does) {
            case Does::Pulls: {  // 0x105e70
                begin(ride, Does::Rides, s.rides, out.at);
                V3 way = out.way;
                physics::normalize(way);
                ride.to.turn = physics::multiply(worldPlace().turn, physics::bringXY(way, {0, 0, 1}));
                world.send(ride.end == 0 ? s.up : s.down, this, &car.root());
                return false;
            }
            case Does::Rides: {  // 0x105fe0: with the time of the ride, not with m1_pullPushTime
                begin(ride, Does::Pushes, s.rides, out.at);
                const V3 way = physics::axisX(ride.to.turn);
                V3& to = ride.to.position;
                const double far = s.pushed;
                to = {way.x * far + to.x, way.y * far + to.y, static_cast<double>(f32(way.z * far)) + to.z};
                world.send(s.push, this, &car.root());
                return false;
            }
            case Does::Pushes: break;
        }
        const physics::Motion speed{physics::axisX(car.root().place().turn) * static_cast<double>(ride.speed), {}};  // 0x1069e0
        physics::jointOf(*car.root().body).steer(&speed.linear.x, 9);
        keptOut.push_back({&car, world.time(), s.keepsOut});
        world.send(s.eject, this, &car.root());
        return true;
    }
};

}  // namespace

RERUN_FUNC(jh_Elevator, Shared, Elevator);

}  // namespace rerun::world
