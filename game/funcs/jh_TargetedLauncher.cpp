// Throws what runs onto it so that it comes down at a given point (the ramps in space)
#include <cmath>

#include "funcs/arena.h"
#include "funcs/launch.h"
#include "funcs/moves.h"
#include "funcs/throw.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::V3;

constexpr float kDegree = 0.017453292f, kDegrees = 57.29578f;  // 0x27d020, 0x27e738

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = 0;                            // +34
    bool passes = true, onlyCars = true;           // +38, +39
    funcs::Approach how{true, false, true};        // +3a, +3b, +44
    float leastAngle = -15, mostAngle = 15;        // +3c, +40: degrees
    float slowest = 0, fastest = 100;              // +48, +4c
    bool passesAsItFlies = true;                   // +50: goes through the launcher until it is down, else for so long
    float passesThrough = 0;                       // +54
    bool looseAsItFlies = true;                    // +58
    float loose = 0;                               // +5c
    bool untilGround = false;                      // +60
    float rests = 0;                               // +64: takes nobody so long after a throw
    bool flies = false;                            // +68
    std::string fx;                                // +6c: hangs on what it throws
    MessageList launched;                          // +74
    void load(Fields& f) override {
        f("m1_collisionSensorId", sensor), f("m1_cancelAllCollisions", passes), f("m1_onlyVehicle", onlyCars), f("m1_acceptOnPosition", how.byPlace);
        f("m1_acceptTestHorizontal", how.flat), f("m1_minAcceptAngle", leastAngle), f("m1_maxAcceptAngle", mostAngle), f("m1_directedSpeed", how.towards);
        f("m1_minSpeed", slowest), f("m1_maxSpeed", fastest), f("m1_disableCollisionForLaunchTime", passesAsItFlies);
        f("m1_disableCollisionTime", passesThrough), f("m1_disableControlForLaunchTime", looseAsItFlies), f("m1_disableControlTime", loose);
        f("m1_reenableControlOnCollision", untilGround), f("m1_disableLauncherTime", rests), f("m1_setCanFly", flies), f("m1_attachOnLaunchPid", fx);
        f("m1_launchMessages", launched);
    }
};

struct TargetedLauncher final : Func {
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    bool atAngle = false, ownAngle = true;  // +14, +15: thrown at an angle, that of its own x axis; else so fast along the ground
    float angleOrSpeed = 0;                 // +18: degrees, or metres in a second
    bool toTarget = false;                  // +1c: to a marked pack (jh_DumbTarget), else to a place
    int32_t group = 0, number = 0;          // +20, +24
    V3 place, facing;                       // +28, +34: `facing` is read and used for nothing
    MessageList launched;                   // +40
    bool tells = false, shows = false;      // +48, +49: for the makers: writes what it does, draws its aim; no pack of the discs has them on
    void load(Fields& f) override {
        f("m0_launchAtAngle", atAngle), f("m0_angleFromXAxis", ownAngle), f("m0_launchVariable", angleOrSpeed), f("m0_targetDumbTarget", toTarget);
        f("m0_dumbTargetGroup", group), f("m0_dumbTargetNumber", number), f("m0_targetPosition", place), f("m0_targetOrientation", facing), f("m0_launchMessages", launched);
        f("m0_verbose", tells), f("m0_drawSetup", shows);
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0xf38e0
        if (message.kind == MessageKind::Spawned) world.after(0, {&start, this, 0});
        Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {
        const Shared& s = data();
        if (!funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        const auto answer = s.passes ? physics::Answer::Ignore : physics::Answer::Go;
        Pack& other = *c.other->pack->owner->rootPack();
        if (static_cast<double>(s.rests) + last_ > world.time() || !takes(other)) return answer;
        launch(other);
        return physics::Answer::Ignore;
    }
    void drop() override { launched.clear(), target_ = {}, Func::drop(); }
    void state(StateHash& h) const override { Func::state(h), h.add(last_), h.add(target_); }

private:
    static void start(World& world, Object* object, int) {  // 0xf3530
        auto& self = *static_cast<TargetedLauncher*>(object);
        if (self.packInactive) return;
        self.last_ = 0;
        self.target_ = self.toTarget ? funcs::findTarget(world, self.group, self.number) : nullptr;
    }
    bool takes(const Pack& other) const {  // 0xf3590
        const Shared& s = data();
        if (s.onlyCars && other.kind() != 6) return false;
        const double speed = funcs::speedAt(*this, other, s.how);
        if (!(speed >= s.slowest && speed <= s.fastest)) return false;
        const double angle = funcs::angleAt(*this, other, s.how) * kDegrees;
        return angle >= s.leastAngle && static_cast<float>(angle) <= s.mostAngle;
    }

    void launch(Pack& other) {  // 0xf3b10
        V3 to = place;
        if (toTarget) {
            if (!target_ || !target_->acts()) return;
            to = target_->worldPoint();
        }
        float seconds;
        if (atAngle) {
            float angle = static_cast<float>(static_cast<double>(angleOrSpeed) * kDegree);
            if (ownAngle) {
                const V3 x = physics::axisX(worldPlace().turn);
                angle = static_cast<float>(physics::arcTangent(x.z, std::sqrt(x.x * x.x + x.y * x.y)));
            }
            seconds = funcs::throwAt(world, other, to, angle);
        } else {
            seconds = funcs::throwTo(world, other, to, angleOrSpeed);
        }
        last_ = world.time();
        const Shared& s = data();
        world.space->ignore(*pack()->body, *other.body, s.passesAsItFlies ? seconds : s.passesThrough);
        funcs::loseHold(other, s.looseAsItFlies ? seconds : s.loose, s.untilGround);
        if (s.flies) {
            other.notes.get<CanFly>().on = true;
            world.after(seconds, {[](World&, Object* car, int) {  // 0xf3a90
                                      auto& pack = *static_cast<Pack*>(car);
                                      if (pack.active) pack.notes.get<CanFly>().on = false;
                                  }, &other, 0});
        }
        if (!s.fx.empty())
            if (const Ref<Pack> made = funcs::throwBatch(world, s.fx, other.root().place(), other.root().speed())) made->attachLater(other.root(), {});
        world.send(static_cast<Shared&>(*shared).launched, this, &other.root());
        world.send(launched, this, &other.root());
    }

    float last_ = 0;      // +4c
    Weak<Func> target_;   // +50
};

}  // namespace
RERUN_FUNC(jh_TargetedLauncher, Shared, TargetedLauncher);
}  // namespace rerun::world
