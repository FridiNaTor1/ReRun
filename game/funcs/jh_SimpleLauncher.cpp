// Throws what runs onto it: partly where it was going, partly along its own x axis (the hay carts)
#include "funcs/arena.h"
#include "funcs/launch.h"
#include "funcs/moves.h"
#include "funcs/throw.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float push = 50;                         // +34
    bool byMass = true, perSecond = false;   // +38, +39
    float itsWay = 0, ownWay = 1;            // +3c, +40: how much of each
    int32_t sensor = 1;                      // +44
    bool onlyCars = true, passes = false;    // +48, +49
    funcs::Approach how;                     // +4a to +4c
    // +50, +54. The angle that they are compared with is in radians, though the files give degrees: so nobody comes at too large a one
    float leastAngle = 20, mostAngle = 15;
    float slowest = 0;                       // +58
    float notAgain = 1, passesThrough = 0, loose = 1;  // +5c, +60, +64: seconds
    bool untilGround = true, adds = true, flies = false;  // +68, +69, +6a
    MessageList launched;                    // +6c
    void load(Fields& f) override {
        f("m1_pushForce", push), f("m1_scaleForceByMass", byMass), f("m1_scaleForceByInvDt", perSecond), f("m1_launcheeDirFactor", itsWay);
        f("m1_launcherDirFactor", ownWay), f("m1_sensorId", sensor), f("m1_onlyVehicle", onlyCars), f("m1_cancelPrim", passes);
        f("m1_acceptTestHorizontal", how.flat), f("m1_acceptOnPosition", how.byPlace), f("m1_directedMinSpeed", how.towards);
        f("m1_minAcceptAngle", leastAngle), f("m1_maxAcceptAngle", mostAngle), f("m1_minSpeed", slowest), f("m1_denyRelaunchTime", notAgain);
        f("m1_cancelCollisionsTime", passesThrough), f("m1_disableControlTime", loose), f("m1_enableControlOnContact", untilGround);
        f("m1_isAdditive", adds), f("m1_setCanFly", flies), f("m1_launchMessages", launched);
    }
};

struct SimpleLauncher final : Func {
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void receive(const Message& message, const Delivery& delivery) override {  // 0xf63d0
        if (message.kind == MessageKind::Command) {
            const uint32_t command = static_cast<const Command&>(message).command & 0xff;
            if (command <= 1) works_ = command == 0;
        }
        Func::receive(message, delivery);
    }
    void packActive(bool active) override {  // 0xf6840
        if (active) works_ = true;
        else thrown_.clear();
    }
    void drop() override { thrown_.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h), h.add(works_);
        for (const Thrown& t : thrown_) h.add(t.pack), h.add(t.when);
    }

    physics::Answer contact(const physics::Contact& c) override {
        Pack& other = *c.other->pack->owner->rootPack();
        Pack& hit = *c.frame->pack->owner;
        if (&hit != pack() && c.other->pack->owner != pack() && other.kind() == 1) {
            // A car that it has thrown is down again: on something that cannot move
            const physics::Frame* top = c.other;
            while (top->parent) top = top->parent;
            if (top->joint->ways()) return physics::Answer::Go;
            listenTo(hit, false);
            hit.notes.get<CanFly>().on = false;
            return physics::Answer::Go;
        }
        if (!funcs::sensorHears(data().sensor, c)) return physics::Answer::Go;
        if (takes(other)) launch(other);
        return data().passes ? physics::Answer::Ignore : physics::Answer::Go;
    }

private:
    bool takes(const Pack& other) {  // 0xf6550
        const CanFly* note = other.notes.find<CanFly>();
        if (note && note->on) return false;
        const Shared& s = data();
        std::erase_if(thrown_, [&](const Thrown& t) { return static_cast<double>(world.time()) - t.when >= s.notAgain; });  // 0xbf240
        for (const Thrown& t : thrown_)
            if (t.pack == &other) return false;
        if (s.onlyCars && other.kind() != 6) return false;
        if (funcs::speedAt(*this, other, s.how) < s.slowest) return false;
        const double angle = funcs::angleAt(*this, other, s.how);
        return angle >= s.leastAngle && static_cast<float>(angle) <= s.mostAngle;
    }

    void launch(Pack& other) {  // 0xf69a0
        if (!works_) return;
        const Shared& s = data();
        physics::Frame& root = *other.root().body;
        V3 its = root.speed.linear, own = physics::axisX(worldPlace().turn);
        physics::normalize(its), physics::normalize(own);
        const f32 y1 = its.y * s.itsWay, z1 = its.z * s.itsWay, y2 = own.y * s.ownWay, z2 = own.z * s.ownWay;
        V3 way{its.x * s.itsWay + own.x * s.ownWay, y1 + y2, z1 + z2};
        physics::normalize(way);
        way = way * static_cast<double>(s.push);
        if (s.byMass) way = way * physics::wholeBody(root).bundledMass;
        if (!s.adds) {
            if (!s.perSecond) way = way * static_cast<double>(world.stepLength());
            funcs::throwWith(other, {way, {}}, 5);
        } else {
            if (s.perSecond) way = way * f32(1.0 / world.stepLength());
            world.space->push(root, {way, {}});
        }
        if (s.notAgain > 0) thrown_.push_back({&other, world.time()});
        if (s.loose > 0) funcs::loseHold(other, s.loose, s.untilGround);
        if (s.passesThrough > 0) world.space->ignore(*pack()->body, *other.body, s.passesThrough);
        if (s.flies) {
            other.notes.get<CanFly>().on = true;
            if (std::ranges::none_of(other.contacts, [this](const Weak<Func>& f) { return f == this; })) listenTo(other, true);
        }
        const Delivery delivery{worldPlace(), worldSpeed(), &other.root(), this};
        world.send(static_cast<Shared&>(*shared).launched, this, &other.root(), &delivery);
    }

    struct Thrown {
        Weak<Pack> pack;
        float when = 0;
    };
    bool works_ = false;           // +18
    std::vector<Thrown> thrown_;   // +1c
};

}  // namespace
RERUN_FUNC(jh_SimpleLauncher, Shared, SimpleLauncher);
}  // namespace rerun::world
