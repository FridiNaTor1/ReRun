// The alligators of JG1's river. One swims about its home, goes after the first car that comes near and snaps at it. Outside its waters it turns back,
// and is gone as soon as nobody sees it.
#include <algorithm>
#include <cmath>
#include <numbers>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/match_parts.h"
#include "physics/constraints.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/note.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    struct Swim {
        float forward = 0, turning = 0;
    } calm, hunt;                            // +38, +40
    int32_t head = 0;                        // +34: which function of the head
    float upright = 0;                       // +48
    float wanders = 0;                       // +4c: a chance in a second
    float home = 0, sees = 0, reach = 0;     // +50, +54, +58: distances
    float near = 0;                          // +5c: then it is where it wanted to go
    int32_t signal = 0;                      // +60
    int32_t swimming = 0, snapping = 0;      // +64, +68: numbers of key frames
    float swimLength = 0, swimScale = 0;     // +6c, +70
    float snapLength = 0, snapsShut = 0;     // +74, +78
    V3 rumble;                               // +80
    void load(Fields& f) override {
        int32_t score = 0;                   // +7c: nothing reads it, a kill counts nothing for anybody
        f("m1_headFuncId", head), f("m1_wanderForwardSpeed", calm.forward), f("m1_wanderTurnRate", calm.turning);
        f("m1_pursuitForwardSpeed", hunt.forward), f("m1_pursuitTurnRate", hunt.turning), f("m1_stabilizeSpeed", upright);
        f("m1_wanderChance", wanders), f("m1_wanderRadius", home), f("m1_attackRadius", sees), f("m1_killRadius", reach), f("m1_distanceTolerance", near);
        f("m1_animSignalId", signal), f("m1_swimFrameId", swimming), f("m1_attackFrameId", snapping);
        f("m1_swimAnimTime", swimLength), f("m1_swimAnimGsvScale", swimScale), f("m1_attackAnimTime", snapLength), f("m1_attackKillTime", snapsShut);
        f("m1_killScoreId", score), f("m1_killRumble", rumble);
    }
};

// What all of them know together (0x294360, 0x2baac4): the cars that were there when the first one came
struct Prey final : Note {
    std::vector<Weak<Pack>> cars;
    int gators = 0;
    void state(StateHash& h) const override {
        h.add(gators);
        for (const Weak<Pack>& car : cars) h.add(car);
    }
};

double squaredWay(const V3& from, const V3& to) {
    const f32 x = to.x - from.x, z = to.z - from.z;
    const double y = to.y - from.y;
    return y * y + z * z + x * x;
}

struct Gator final : Func {
    using Func::Func;
    enum class Doing : uint32_t { Nothing, Idle, Wander, Hunt, Snap };
    V3 home;                              // +14
    bool on = false, frozen = false;      // +20, +2c
    float phase = 0, since = 0;           // +24, +28: of the picture; when it began what it does
    Doing doing = Doing::Nothing;         // +30
    V3 goal;                              // +34
    Weak<Pack> car;                       // +40
    Weak<Func> weapon;                    // +44: what the display says of a wreck
    float home2 = 0, sees2 = 0, reach2 = 0, near2 = 0;  // +48 to +54
    float wanders = 0;                    // +58: a chance in a step

    void load(Fields& f) override { f("m0_wanderCenterGc", home); }
    void drop() override { leave(), car = {}, weapon = {}, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(frozen), h.add(phase), h.add(since), h.add(static_cast<uint32_t>(doing)), h.add(goal), h.add(car);
    }

    void packActive(bool active) override {
        if (active) world.after(0.25f, {[](World&, Object* self, int) { static_cast<Gator*>(self)->begin(); }, this, 0});
        else leave();
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0xcf840
        if (message.kind == MessageKind::Damage) {
            const int now = static_cast<const Damage&>(message).newState;
            if (!frozen) frozen = now >= 2 && now <= 4;
            else if (now == 0) frozen = false;
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xd0380
        if (!on || frozen) return;
        const Shared& s = data();
        funcs::turnUp(*world.space, *pack()->root().body, {0, 0, 1}, s.upright);
        if (squaredWay(worldPoint(), home) <= home2) {
            if (doing != Doing::Snap)
                for (const Weak<Pack>& one : prey().cars) {
                    if (!one || !one->active) continue;
                    const V3 at = one->root().place().position;
                    if (squaredWay(worldPoint(), at) < sees2 && squaredWay(home, at) <= home2) {
                        follow(*one);
                        if (world.setup.rules.overdrive()) break;  // PS2 0x3032e0: the first one, not the last
                    }
                }
        } else {
            if (doing != Doing::Wander) wander();
            if (!world.onAScreen(*pack())) pack()->setDamage(5);
        }
        const float passed = static_cast<float>(static_cast<double>(world.time()) - since);
        switch (doing) {
            case Doing::Nothing: break;
            case Doing::Idle:
                if (funcs::part(world.random) <= wanders) wander();
                break;
            case Doing::Wander:
                if (near2 < squaredWay(worldPoint(), goal)) swim(goal, s.calm);
                else idle();
                break;
            case Doing::Hunt: {
                if (!car || !car->active) idle();
                if (!car) break;  // the original reads on from address 0; no car of a match ever goes for good
                const V3 at = car->root().place().position;
                const double far = squaredWay(worldPoint(), at);
                if (far < reach2) snap();
                else if (far <= sees2 && squaredWay(worldPoint(), home) <= home2) swim(at, s.hunt);
                else idle();
                break;
            }
            case Doing::Snap:
                if (car && car->active) {
                    swim(car->root().place().position, s.hunt);
                    if (passed >= s.snapsShut) bite();
                }
                if (passed > s.snapLength) idle();
                break;
        }
        animate();
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Prey& prey() const { return world.notes.get<Prey>(); }

    void begin() {  // 0xd08b0
        if (packInactive || on) return;
        const Shared& s = data();
        on = true, frozen = false;
        idle();
        Prey& all = prey();
        if (all.gators++ == 0)
            for (const Ref<Pack>& one : world.active)
                if (one->kind() == 6) all.cars.push_back(one.get());
        home2 = f32(static_cast<double>(s.home) * s.home).value(), sees2 = f32(static_cast<double>(s.sees) * s.sees).value();
        reach2 = f32(static_cast<double>(s.reach) * s.reach).value(), near2 = f32(static_cast<double>(s.near) * s.near).value();
        wanders = f32(static_cast<double>(world.stepLength()) * s.wanders).value();
        funcs::showKeyFrames(*pack(), s.swimming);
        phase = 0;
        weapon = pack()->find("dwKillCommentary", false);
    }
    void leave() {  // 0xd0840
        if (!on) return;
        on = false;
        Prey& all = prey();
        if (--all.gators == 0) all.cars.clear();
    }

    void now(Doing what) {
        if (doing == Doing::Snap && what != Doing::Snap) funcs::showKeyFrames(*pack(), data().swimming), phase = 0;  // 0xcfa60
        doing = what;
        since = world.time();
    }
    void idle() { now(Doing::Idle); }                                 // 0xcfcf0
    void follow(Pack& one) { now(Doing::Hunt), car = &one; }          // 0xd0020
    void wander() {                                                   // 0xcfee0
        now(Doing::Wander);
        car = {};
        physics::Q4 turn;
        physics::turnAbout(turn, 2, f32(funcs::aside(world.random) * static_cast<double>(std::numbers::pi_v<float>)));
        const f32 far = funcs::aside(world.random);
        const V3 way = physics::axisX(turn);
        const double most = data().home;
        const f32 x = far * way.x * most, y = far * way.y * most, z = far * way.z;
        goal = {x + home.x, y + home.y, z * most + home.z};
    }
    void snap() {  // 0xd0110
        now(Doing::Snap);
        if (world.setup.rules.overdrive()) goal = car->middle();
        funcs::showKeyFrames(*pack(), data().snapping);
        if (!pack()->children.empty()) {
            const int32_t head = data().head;
            if (Func* func = pack()->children.front()->inSlot(head >= 0 && head <= 3 ? static_cast<uint8_t>(9 + head) : uint8_t{0})) {
                const Ref<Command> message = new Command(world);
                func->receive(*message, {});
            }
        }
        phase = 0;
    }
    void bite() {  // 0xd0270
        if (squaredWay(worldPoint(), car->root().place().position) <= reach2) {
            const Ref<Pack> victim = car.get();
            if (world.setup.rules.overdrive()) {  // HD 0x1326ac, PS2 0x3046a0
                funcs::slash(*victim, {0x1.999998p-2, 5, nullptr, weapon.get()}, goal, physics::axisX(frame->place().turn), 24, frame.get());
                car = {};
                return;
            }
            if (victim->kind() == 6) {
                if (auto* custom = dynamic_cast<funcs::CustomCar*>(victim->find("dp_CustomCar", false))) custom->crushed();
                const V3& r = data().rumble;
                world.shakePad(victim.get(), r.x.value(), r.y.value(), r.z.value(), 9);
            }
            victim->setDamage(5, nullptr, weapon.get(), 0);
        }
        car = {};
    }

    void swim(const V3& to, const Shared::Swim& how) {  // 0xcfb40
        physics::Frame& root = *pack()->rootPack()->root().body;
        V3 way = to - worldPoint();
        normalize(way);
        way.z = 0;
        const physics::Q4 there = physics::bringXY(way, {0, 0, 1});
        const physics::FrameData& body = physics::wholeBody(root);
        const V3 forward = physics::axisX(root.pose.turn) * static_cast<double>(how.forward);
        const V3 turning = physics::axisAngle(physics::turnOver(root.pose.turn, there)) * static_cast<double>(how.turning);
        world.space->push(root, {forward * static_cast<double>(body.bundledMass), turning * static_cast<double>(body.bundledInertia)});
    }

    void animate() {  // 0xcfdd0
        const Shared& s = data();
        if (doing == Doing::Snap) {
            phase = std::max(std::min(f32(static_cast<double>(world.stepLength()) + phase).value(), s.snapLength), 0.0f);
        } else {
            const V3& v = pack()->root().speed().linear;
            const double on_ = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) * s.swimScale * world.stepLength() + phase;
            phase = f32(on_ - funcs::whole(on_ / s.swimLength - 0.5) * static_cast<double>(s.swimLength)).value();
        }
        pack()->setSignal(s.signal >= 0 && s.signal <= 3 ? s.signal + 1 : 0, phase);
    }
};

}  // namespace

RERUN_FUNC(jh_Gator, Shared, Gator);

}  // namespace rerun::world
