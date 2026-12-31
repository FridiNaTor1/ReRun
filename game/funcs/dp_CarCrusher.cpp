// DS4's car crusher (0x966e0): a car that touches its mouth is held before it, sucked in, pressed to a cube of scrap and spat out in front of it.
#include <algorithm>
#include <array>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/marks.h"
#include "funcs/pull.h"
#include "funcs/switches.h"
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

// Seconds since it took the car: 0x27c460, 0x2ba328, 0x2ba32c, 0x2ba330 (0x205800)
constexpr float kSucks = 0.375f, kCrushes = 0.75f, kSpits = 2.25f;
constexpr auto kLetsGo = static_cast<float>(2.25 + 1.85);
constexpr float kIsCube = 3.35f;   // how long the car stays so
constexpr float kIsMarked = 1.85f;  // after it is spat out
const V3 kBefore{-1.5, 0, 8}, kInside{-1.5, 0, 3}, kFront{5, 0, 3};          // 0x28d528, 0x28d534, 0x28d540
const std::array<V3, 2> kPipes{V3{1.12f, 1.9f, 4.65f}, V3{-6.75f, 0.24f, 4.75f}};  // 0x28d54c
constexpr std::array<uint8_t, 5> kSlots{0x0f, 0x11, 0x0f, 0x10, 0x11};       // 0x27c48c: what goes on with each puff
const physics::SoftForm kPoints{0, 1};

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string cube, smoke;   // +34, +3c
    Ref<Object> grabs, crunches;  // +44, +4c
    void load(Fields& f) override {
        Ref<Object> spits;     // +54: never played, and the disc has none
        f("boxPid", cube), f("smokePid", smoke), f("m_l1_soundGrab", grabs), f("m_l1_soundCrunch", crunches), f("m_l1_soundSpit", spits);
    }
};

struct Crusher final : Func {
    using Func::Func;
    enum class Does { Nothing, Holds, Sucks, Crushes };
    float began = 0;            // +1c
    Does does = Does::Nothing;  // +20
    Ref<Pack> car;              // +24

    void drop() override { car = nullptr, Func::drop(); }
    void state(StateHash& h) const override { Func::state(h), h.add(began), h.add(static_cast<uint32_t>(does)), h.add(car); }

    physics::Answer contact(const physics::Contact& c) override {
        if (!funcs::isSensor(1, c)) return physics::Answer::Go;
        Pack& other = *c.other->pack->owner;
        // The later versions crush whatever is not fast (PS2 0x262fe0), the Xbox only cars
        const bool fits = world.setup.rules.overdrive() ? !other.body->still : other.kind() == 6;
        if ((c.otherShape->byte(0x0f) & 0x11) != 0 || does != Does::Nothing || !fits || !other.isRoot() || !other.active) return physics::Answer::Ignore;
        if (const OnMagnet* magnet = other.notes.find<OnMagnet>(); magnet && magnet->on) return physics::Answer::Ignore;
        car = &other;
        car->standAside(true);
        car->setDamage(2, nullptr, nullptr, 12);
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(*car)) its->takeOver(kLetsGo, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        if (Camera* camera = world.cameraOf(car.get())) camera->standStillFor(kLetsGo, 2);
        does = Does::Holds, began = world.time();
        return physics::Answer::Ignore;
    }

    void step() override {  // 0x965e0
        if (does == Does::Nothing) return;
        if (!car->active) return rest();
        const auto since = static_cast<float>(static_cast<double>(world.time()) - began);
        hold();
        if (does == Does::Holds && since >= kSucks) {
            world.space->softBodies().bendAsOne(*car->root().body);
            does = Does::Sucks;
            play(data().grabs);
        } else if (does == Does::Sucks && since >= kCrushes) {
            does = Does::Crushes;
            puff(world, this, 0);
            crush();
            play(data().crunches);
        } else if (does == Does::Sucks) {
            suck(static_cast<float>((static_cast<double>(world.time()) - (static_cast<double>(began) + kSucks)) / kSucks));
        } else if (does == Does::Crushes && since >= kSpits) {
            spit();
            rest();
        }
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    bool later() const { return world.setup.rules.overdrive(); }
    void rest() { car = nullptr, does = Does::Nothing; }  // 0x959d0
    void play(const Ref<Object>& sound) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, frame->place().position, {}});
    }

    void hold() {  // 0x95b10
        physics::Frame& root = *car->rootPack()->root().body;
        if (does == Does::Sucks) {
            physics::pushToSpeed(root, {}, 5);
            return;
        }
        const V3 to = point(pack()->rootPack()->root().place(), does == Does::Holds ? kBefore : kInside);
        physics::pushInWorld(root, {physics::springPull(to - root.pose.position, root.speed.linear, 4, 1), {}}, 5);
    }

    void suck(float part) {  // 0x95c20: its points go into the mouth, the near ones first
        physics::SoftBody* body = world.space->softBodies().bend(*car->root().body);
        if (!body) return;
        if (body->priority <= 2) body->priority = 2, body->setSpring(16, 1);
        const physics::SoftPoints rest = body->rest(kPoints);
        physics::SoftPoints by{kPoints, std::vector<V3>(rest.at.size())};
        const V3 mouth = point(frame->place(), kInside);
        const physics::Pose place = car->root().place();
        std::vector<f32> ways;
        f32 most = -1;
        for (size_t i = 0; i < rest.at.size(); i++) {
            const V3 way = by.at[i] = mouth - point(place, rest.at[i]);
            ways.emplace_back(std::sqrt(static_cast<double>(way.z) * way.z + static_cast<double>(way.y) * way.y + static_cast<double>(way.x) * way.x));
            if (ways.back() > most) most = ways.back();
        }
        const f32 share = 1.0 / most, twice = static_cast<double>(part) + part;
        for (size_t i = 0; i < ways.size(); i++) {
            const f32 much = std::clamp(1.0 - static_cast<double>(share) * ways[i] + twice, 0.0, 1.0);
            by.at[i] = rotateBack(place.turn, by.at[i]) * static_cast<double>(much);
        }
        body->push(by, f32(body->spring.way / (world.space->softBodies().time.rate - body->spring.speed)));
    }

    void crush() {  // 0x95e90
        car->hidden = true;
        physics::SoftBodies& all = world.space->softBodies();
        physics::Frame& root = *car->root().body;
        all.bendAsData(root);
        if (root.soft) {
            physics::SoftBody& body = all.force(root);
            if (body.priority <= 7) body.priority = 7, body.setSpring(8, 1);
            physics::SoftPoints growth = body.rest(kPoints);
            const double left = later() ? 0 : 0.125;  // PS2 0x262a20: the pull goes to nothing, its own spring holds against it
            for (V3& p : growth.at) p = {p.x * left - p.x, p.y * left - p.y, p.z * left - p.z};
            funcs::pull(world, body, std::move(growth), kIsCube, 2, 7);
        }
        if (!later()) box(kIsCube);
    }

    void box(float seconds) {
        const Ref<Pack> cube = world.makeBatch(data().cube);
        if (!cube) return;
        cube->attachLater(car->root(), {});
        world.after(seconds, {[](World&, Object* self, int) { static_cast<Pack*>(self)->detachLater(true); }, cube.get(), 0});  // 0x95660
    }

    static void puff(World& world, Object* self, int which) {  // 0x96250: from both pipes
        auto& own = *static_cast<Crusher*>(self);
        if (own.packInactive) return;
        const f32 ahead = static_cast<double>(world.stepLength()) + world.stepLength();
        for (const V3& pipe : kPipes) {
            const V3 from = physics::softPoint(*own.frame->body, pipe);
            if (world.setup.rules.overdrive()) {  // PS2 0x262b90, HD 0x31730, 0x321d8
                world.bursts.puffs(world, 3, {from, {}}, 1);
                continue;
            }
            const Ref<Pack> smoke = world.makeBatch(own.data().smoke);
            if (!smoke) break;
            std::array<f32, 4> turn;
            turn[0] = funcs::part(world.random);
            for (size_t i = 1; i < 4; i++) turn[i] = funcs::aside(world.random);
            const double by = 1.0 / std::sqrt(static_cast<double>(turn[0]) * turn[0] + static_cast<double>(turn[1]) * turn[1] + static_cast<double>(turn[2]) * turn[2] + static_cast<double>(turn[3]) * turn[3]);
            V3 speed;
            speed.x = 2 * funcs::aside(world.random);
            speed.y = 2 * funcs::aside(world.random);
            speed.z = 2 * (funcs::part(world.random) + 1);
            const V3 at{static_cast<double>(speed.x) * ahead + from.x, static_cast<double>(from.y) + f32(static_cast<double>(speed.y) * ahead),
                        static_cast<double>(from.z) + f32(static_cast<double>(speed.z) * ahead)};
            smoke->setPlace({at, {turn[0] * by, turn[1] * by, turn[2] * by, turn[3] * by}});
            smoke->setSpeed({speed, {}});
            smoke->activate();
        }
        funcs::switchSlot(*own.pack(), kSlots[static_cast<size_t>(which)], true);
        if (which + 1 < 5) world.after(0.34f, {puff, self, which + 1});
    }

    void spit() {  // 0x957b0
        car->setPlace({point(frame->place(), kFront), frame->place().turn});
        const physics::Q4 turn = pack()->rootPack()->root().place().turn;
        const physics::Motion speed{physics::axisX(turn) * 48.0, physics::axisY(turn) * 6.0};
        physics::jointOf(*car->root().body).steer(&speed.linear.x, 5);
        car->standAside(false);
        car->hidden = false;
        if (later()) box(kIsMarked);  // PS2 0x2621d0
        world.space->ignore(*pack()->rootPack()->body, *car->body, 0.25);
        world.after(kIsMarked, {[](World&, Object* self, int) {  // 0x95760
            auto& pack = *static_cast<Pack*>(self);
            if (!pack.active) return;
            pack.setDamage(0);
            if (funcs::Car* its = funcs::carOf(pack)) its->takeOver(0, 2, 0);
        }, car.get(), 0});
    }
};

}  // namespace

RERUN_FUNC(dp_CarCrusher, Shared, Crusher);

}  // namespace rerun::world
