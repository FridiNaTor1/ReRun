// DS4: a telephone wire (0xd1d00, 0xd2730). A car that falls on it pulls it down for half a second, then it throws the car back into the arena.
#include <algorithm>
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/moves.h"
#include "funcs/throw.h"
#include "funcs/weapon.h"
#include "funcs/wire_bridge.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;
using Control = physics::CarControl;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float deep = 0;                         // +34
    float stretches = 0;                    // +38: seconds
    Ref<Object> pulled, released, throws_, hit;  // +40 to +58
    void load(Fields& f) override {
        float unread = 0;  // +3c
        f("m1_stretchDistance", deep), f("m1_stretchTime", stretches), f("m1_resetDelay", unread);
        f("m1_stretchSound", pulled), f("m1_unstretchSound", released), f("m1_launchSound", throws_), f("m1_hitSound", hit);
    }
};

struct WireBridge final : Func, funcs::WireBridge {
    using Func::Func;
    struct Thrown {
        Weak<Pack> car;
        float began = 0;
        V3 to;
    };
    bool on = false;              // +4d
    float rests = 0;              // +50: its height
    float since = 0;              // +54
    Weak<Pack> car;               // +80: that pulls it down
    std::vector<Thrown> thrown;   // +84

    void load(Fields& f) override {
        float x = 0, y = 0, z = 0;
        f("m0_launchTarget", to), f("m0_maxOffsetX", x), f("m0_maxOffsetY", y), f("m0_maxOffsetZ", z), aside = {x, y, z};
        f("m0_launchAngle", speed), f("m0_controlCamera", takesCamera), f("m0_cameraOffset", cameraAt);
        f("m0_cLaunch", glides), f("m0_cLaunchTime", seconds), f("m0_arcHeight", height), f("m0_playForCamera", atCamera);
    }
    void drop() override { car = nullptr, thrown.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(rests), h.add(since), h.add(car), h.add(to);
        for (const Thrown& t : thrown) h.add(t.car), h.add(t.began), h.add(t.to);
    }

    void runs(bool active) override {
        if (!active) on = false;
    }
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned)
            world.after(0, {[](World&, Object* object, int) {  // 0xd1a20
                                auto& self = *static_cast<WireBridge*>(object);
                                if (self.packInactive) return;
                                self.on = true, self.rests = self.worldPoint().z.value(), self.car = nullptr;
                            },
                            this, 0});
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        Pack& other = *c.other->pack->owner->rootPack();
        if (!(car && car->active) && other.kind() == 6) {
            funcs::holdStill(other);
            play(data().pulled, other), play(data().hit, other);
            car = &other, since = world.time();
        }
        Func::contact(c);
        return physics::Answer::Stop;
    }

    void step() override {
        if (!on) return;
        if (car && car->active) {
            const double down = static_cast<double>(rests) - car->root().place().position.z;
            if (down < 0) return;  // those on their way stay as they are, too
            if (data().deep - down <= static_cast<double>(0.001f)) {
                letGo();
                if (physics::SoftBody* soft = bent(); soft && soft->priority < 3) soft->priority = 2, soft->setForce({75, 0.75f});  // 0xd1480
            } else {
                pull();
                bend();
            }
        }
        if (!glides) return;
        for (size_t i = thrown.size(); i-- > 0;) {
            Thrown& t = thrown[i];
            if (!t.car || !t.car->active) {
                thrown.erase(thrown.begin() + static_cast<std::ptrdiff_t>(i));
            } else if (!glide(t)) {
                t.car->notes.get<CanFly>().on = false;
                t.car = nullptr;
                return;  // the others only in the next step
            }
        }
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    physics::SoftBody* bent() const { return world.space->softBodies().bend(*frame->body); }
    void play(const Ref<Object>& sound, const Pack& by) {
        const auto* one = dynamic_cast<const Resource*>(sound.get());
        if (!one) return;
        const Camera* camera = atCamera ? world.cameraOf(&by) : nullptr;
        world.hear(*this, {&one->data, camera ? camera->place.position : worldPoint(), {}});
    }

    void pull() {  // 0xd16a0
        Pack& pulls = *car;
        if (funcs::Car* its = funcs::carOf(pulls)) its->takeOver(0.1f, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        const f32 part = std::clamp((static_cast<double>(world.time()) - since) / data().stretches, 0.0, 1.0);
        physics::Pose place = pulls.root().place();
        place.position.z = static_cast<double>(rests) - physics::sine(part * static_cast<double>(1.5707964f)) * data().deep;
        pulls.setPlace(place);
        const physics::Motion none;
        physics::jointOf(*pulls.root().body).steer(&none.linear.x, 9);
        if (!takesCamera) return;
        if (Camera* camera = world.cameraOf(&pulls)) camera->goTo(point(pack()->rootPack()->root().place(), cameraAt), nullptr, false, 2);
    }

    void bend() {  // 0xd1570: to under the car
        physics::SoftBody* soft = bent();
        if (!soft) return;
        V3 under = car->root().place().position;
        under.z = under.z - funcs::boxAtRest(*car).half.z;
        if (soft->priority < 3) soft->priority = 2, soft->setForce({500, 1});
        physics::SoftPoints by{{0, physics::SoftForm::Curved}, std::vector<V3>(7)};
        by.at[3] = pointBack(worldPlace(), under);
        soft->push(by, f32(soft->spring.way / (world.space->softBodies().time.rate - soft->spring.speed)));
    }

    void letGo() {  // 0xd23d0
        const Ref<Pack> flies = car.get();
        play(data().released, *flies), play(data().throws_, *flies);
        const V3 at = funcs::aside(world.random, to, aside);
        float takes = seconds;
        if (!glides) {
            takes = funcs::throwTo(world, *flies, at, speed);
        } else {
            flies->notes.get<CanFly>().on = true;
            thrown.push_back({flies.get(), world.time(), at});
        }
        if (funcs::Car* its = funcs::carOf(*flies))
            its->takeOver(takes, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer | Control::kEndsOnGround);
        world.space->ignore(*pack()->rootPack()->body, *flies->body, static_cast<double>(takes) + 2.0);
        car = nullptr;
    }

    // As jh_ControlledRebounder, but counted from the wire: first straight up, then over in half a wave. False when it is there
    bool glide(const Thrown& t) {
        const V3 own = worldPoint();
        const f32 up = t.to.z - own.z;
        const double y = static_cast<double>(t.to.y) - own.y;
        V3 way{t.to.x - own.x, y, 0};
        const f32 flat = std::sqrt(static_cast<double>(way.x) * way.x + y * y);
        physics::normalize(way);
        const double high = height, perSecond = 1.0 / seconds;
        const f32 curve = std::sqrt((high * high + static_cast<double>(flat) * flat * 0.25) * 0.5) * kPi;
        const f32 fast = (static_cast<double>(up) + curve) * perSecond;
        const f32 turns = (seconds - static_cast<double>(curve) / fast) * perSecond;
        f32 part = (static_cast<double>(world.time()) - t.began) * perSecond;
        if (part < 0) part = 0;
        else if (part > 1) return false;
        double rise, across = 0;
        if (part <= turns) {
            rise = static_cast<double>(up) * fast / (static_cast<double>(fast) * seconds - curve);
        } else {
            const f32 one = 1.0 / static_cast<double>(curve);
            rise = physics::cosine((static_cast<double>(part) - turns) / (1.0 - static_cast<double>(turns)) * kPi) * one * fast * high * kPi;
            across = static_cast<double>(one) * fast * flat;
        }
        const f32 none = 0.0 * rise, sideX = way.x * across, sideY = way.y * across, sideZ = way.z * across;
        physics::Motion motion;
        motion.linear = {static_cast<double>(none) + sideX, static_cast<double>(none) + sideY, (up < 0 ? -rise : rise) + sideZ};
        physics::jointOf(*t.car->root().body).steer(&motion.linear.x, 5);
        return true;
    }
    static constexpr double kPi = 3.14159274101257324;
};

}  // namespace

RERUN_FUNC(jh_WireBridge, Shared, WireBridge);

}  // namespace rerun::world
