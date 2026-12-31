// DS4's crane (0xd46b0): told to, its magnet looks for a car, pulls it up, swings with it to the car crusher and drops it there.
#include <algorithm>
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/marks.h"
#include "funcs/moves.h"
#include "funcs/rod.h"
#include "funcs/whose.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t group = 0, magnet = 0, crusher = 0;     // +34 to +3c: targets
    float near = 0;                                 // +40: from here on it pulls a car
    float holds = 0;                                // +48: before it swings
    float swings = 0, stops = 0, comesBack = 0;     // +4c to +54: seconds
    int32_t arm = 0, body = 0, length = 0;          // +58 to +60: signals
    float armRests = 0, bodyRests = 0, most = 0;    // +64 to +6c: angles
    int32_t rod = 0;                                // +70: which of the pack's functions, by its slot
    V3 rodAt, carAt, looks;                         // +74, +80, +8c: on the magnet: where the rod ends, where a car hangs, where the car's z goes
    float sticks = 0;                               // +98: so near it hangs
    float pull = 0, damping = 0;                    // +9c, +a0
    float active = 0;                               // +a4: seconds
    float follows = 0;                              // +a8
    float still = 0, stillDamping = 0;              // +ac, +b0
    V3 shake;                                       // +b4
    MessageList on, off, attach, detach, track, untrack, dropping, dropped;  // +c0 to +f8
    void load(Fields& f) override {
        float unread = 0;  // +44
        f("m1_gagGroupId", group), f("m1_magnetNumber", magnet), f("m1_carCrusherNumber", crusher), f("m1_targetMinRadius", near), f("m1_targetMaxRadius", unread);
        f("m1_postAttractWaitTime", holds), f("m1_dropTime", swings), f("m1_stopTime", stops), f("m1_resetTime", comesBack);
        f("m1_armRotateSignalId", arm), f("m1_bodyRotateSignalId", body), f("m1_armExtendSignalId", length);
        f("m1_armRestAngle", armRests), f("m1_bodyRestAngle", bodyRests), f("m1_bodyMaxAngle", most), f("m1_springId", rod);
        f("m1_magnetAttachCraneLc", rodAt), f("m1_magnetAttachTargetLc", carAt), f("m1_magnetAttachZ", looks), f("m1_magnetAttachTargetD", sticks);
        f("m1_magnetAttractKs", pull), f("m1_magnetAttractKd", damping), f("m1_magnetActiveTime", active), f("m1_magnetTrackKs", follows);
        f("m1_magnetStopKs", still), f("m1_magnetStopKd", stillDamping), f("m1_attachRumble", shake);
        f("m1_magnetActivateMsgs", on), f("m1_magnetDeactivateMsgs", off), f("m1_attachMsgs", attach), f("m1_detachMsgs", detach);
        f("m1_startTrackMsgs", track), f("m1_endTrackMsgs", untrack), f("m1_startDropMsgs", dropping), f("m1_endDropMsgs", dropped);
    }
};

struct Crane final : Func {
    using Func::Func;
    enum class Does : uint32_t { Nothing, Waits, Swings, Stops, ComesBack };
    enum class Car : uint32_t { None, Followed, Pulled, Hangs };
    struct Way {
        float arm = 0, body = 0, length = 0;
        void state(StateHash& h) const { h.add(arm), h.add(body), h.add(length); }
    };
    MessageList magnetOn, magnetOff;       // +14, +1c
    bool on = false, active = false;       // +24, +25
    bool tracks = false;                   // +26
    Weak<Pack> killer;                     // +28
    Does does = Does::Nothing;             // +34
    Way now;                               // +3c, +38, +40
    float since = 0, seconds = 0;          // +44, +60
    Way from, to;                          // +48, +54
    Weak<Pack> magnet;                     // +64
    Weak<Func> rod;                        // +68
    std::vector<Weak<Pack>> cars;          // +6c: that were there when the level began
    Weak<Pack> car;                        // +70
    Car stage = Car::None;                 // +74
    float activeSince = 0;                 // +80
    V3 drops;                              // +84: over the crusher
    Way dropsWay;                          // +94, +90, +98
    f32 near, sticks;                      // +9c, +a0: squared

    void load(Fields& f) override { f("m0_magnetActivateMsgs", magnetOn), f("m0_magnetDeactivateMsgs", magnetOff); }
    void drop() override { killer = nullptr, magnet = nullptr, rod = nullptr, car = nullptr, cars.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(active), h.add(tracks), h.add(killer), h.add(static_cast<uint32_t>(does)), h.add(since), h.add(seconds);
        now.state(h), from.state(h), to.state(h);
        h.add(car), h.add(static_cast<uint32_t>(stage)), h.add(activeSince);
        for (const Weak<Pack>& each : cars) h.add(each);
    }

    void packActive(bool there) override {
        if (there) world.after(0, {[](World&, Object* self, int) { static_cast<Crane*>(self)->begin(); }, this, 0});
        else on = false;
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Command) {
            if (!on) return;
            if (static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0 && does == Does::Waits) {
                killer = funcs::whoseIs(*delivery.from->pack);
                switchOn();
            }
        }
        Func::receive(message, delivery);
    }

    void step() override {
        if (!on) return;
        if (active) {
            attract();
            follow();
            if (there() && stage != Car::Hangs) {  // 0xd4a50: over it
                V3 at = car->root().place().position;
                at.z = at.z + 25.0;
                const Way way = aim(at);
                now.arm = way.arm, now.body = way.body;
                signal(data().arm, now.arm), signal(data().body, now.body);
            }
        }
        const auto over = [&] { return seconds <= static_cast<double>(world.time()) - since; };
        if (does == Does::Swings) {
            move();
            if (!over()) return;
            since = world.time(), seconds = data().stops, does = Does::Stops;  // 0xd4370
            world.send(data().dropped, this, frame.get());
        } else if (does == Does::Stops) {
            stopMagnet();
            if (!over()) return;
            switchOff();  // 0xd5180
            goes(Does::ComesBack, rests(), data().comesBack);
        } else if (does == Does::ComesBack) {
            move();
            if (over()) goes(Does::Waits, rests(), -1);
        }
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }
    bool there() const { return car && car->active; }
    Way rests() const { return {data().armRests, data().bodyRests, 1}; }
    void goes(Does what, const Way& where, float takes) { since = world.time(), from = now, to = where, does = what, seconds = takes; }
    void signal(int32_t number, float value) { pack()->setSignal(number >= 0 && number <= 3 ? number + 1 : 0, value); }
    // Pushes that weigh as much as what they push
    static void push(World& world, physics::Frame& frame, const V3& linear, const V3& angular) {
        const physics::FrameData& body = physics::wholeBody(frame);
        world.space->push(frame, {linear * static_cast<double>(body.bundledMass), angular * static_cast<double>(body.bundledInertia)});
    }

    void begin() {  // 0xd5460
        if (packInactive) return;
        const Shared& s = data();
        on = true, active = false, stage = Car::None, tracks = false;
        now = {0, 0, 1};
        goes(Does::Waits, rests(), -1);
        move();
        letGo();
        cars.clear();
        for (const Ref<Pack>& one : world.active)
            if (one->kind() == 6) cars.emplace_back(one.get());
        const Func* hook = funcs::findTarget(world, s.group, s.magnet);
        const Func* crusher = funcs::findTarget(world, s.group, s.crusher);
        Func* spring = pack()->inSlot(static_cast<uint8_t>(s.rod >= 0 && s.rod <= 3 ? s.rod + 9 : 0));
        auto* holds = dynamic_cast<funcs::Rod*>(spring);
        if (!hook || !crusher || !holds) {  // a level without the rest of the crane; the original falls over it
            on = false;
            return;
        }
        magnet = hook->pack();
        if (world.setup.rules.overdrive()) magnet->notes.get<OnMagnet>().on = true;  // PS2 0x2fb7d0: the crusher leaves it alone
        rod = spring;
        holds->holdOn(magnet->root(), point(magnet->root().place(), s.rodAt));
        drops = crusher->worldPoint();
        drops.z = static_cast<double>(holds->length()) + drops.z;
        dropsWay = aim(drops);
        near = static_cast<double>(s.near) * s.near, sticks = static_cast<double>(s.sticks) * s.sticks;
    }

    // 0xd4810: how it must stand for its cable to be over a place. The arm begins two frames above its own, and ends one further
    Way aim(const V3& place) const {
        const physics::Frame& own = *frame->body;
        const physics::Frame& arm = *own.children.front()->children.front();
        const V3 foot = pointBack(own.pose, arm.pose.position), there = pointBack(own.pose, place), end = pointBack(own.pose, arm.children.front()->pose.position);
        const f32 y2 = there.y * there.y, x2 = there.x * there.x, away = std::sqrt(static_cast<double>(x2) + y2);
        const f32 aside = std::clamp(static_cast<double>(f32(foot.y / away)), -1.0, 1.0);
        const double most = data().most;
        const auto angle = std::clamp(physics::arcTangent(static_cast<double>(there.y), static_cast<double>(there.x)) - physics::arcTangent(aside, std::sqrt((1.0 + aside) * (1.0 - aside))), -most, most);
        const double x = there.x - foot.x, y = there.y - foot.y;
        const f32 up = end.z - foot.z;
        const double ax = end.x - foot.x, ay = end.y - foot.y;
        return {static_cast<float>(static_cast<double>(1.57079637f) - physics::arcTangent(std::sqrt(x * x + y * y), static_cast<double>(away))), static_cast<float>(angle),
                static_cast<float>(std::sqrt(there.z * there.z + x2 + y2) / std::sqrt(ax * ax + ay * ay + up * up))};
    }

    void move() {  // 0xd40b0
        const float part = seconds > 0 ? std::clamp(static_cast<float>((static_cast<double>(world.time()) - since) / seconds), 0.0f, 1.0f) : 1;
        const auto between = [&](float a, float b) { return static_cast<float>((static_cast<double>(b) - a) * part + a); };
        now = {between(from.arm, to.arm), between(from.body, to.body), between(from.length, to.length)};
        signal(data().arm, now.arm), signal(data().length, now.length), signal(data().body, now.body);
    }

    void track(bool begins) {  // 0xd4280, 0xd42c0
        if (tracks == begins) return;
        tracks = begins;
        world.send(begins ? data().track : data().untrack, this, frame.get());
    }
    void letGo() {  // 0xd4520
        car = nullptr, stage = Car::None;
        track(false);
    }

    void switchOn() {  // 0xd43b0
        if (active) return;
        active = true, activeSince = world.time();
        world.send(data().on, this, &magnet->root()), world.send(magnetOn, this, &magnet->root());
    }
    void switchOff() {  // 0xd4e40
        if (!active) return;
        active = false;
        if (there() && stage == Car::Hangs) {  // 0xd4c30
            const Ref<Pack> one = car.get();
            one->notes.remove<OnMagnet>();
            one->setDamage(1, killer.get()), one->setDamage(0, killer.get());
            one->detachLater(false);
            world.send(data().detach, this, &pack()->rootPack()->root());
        }
        letGo();
        world.send(data().off, this, &magnet->root()), world.send(magnetOff, this, &magnet->root());
    }

    Pack* nearest() const {  // 0xd4d30: not who has told it, nor one that something else has already
        Pack* best = nullptr;
        f32 least = 0;
        for (const Weak<Pack>& each : cars) {
            if (!each || !each->active || each.get() == killer.get()) continue;
            const funcs::Car* its = funcs::carOf(*each);
            if (!its || its->car.control.flags & physics::CarControl::kDisableFlightStabilizer) continue;
            const V3 way = each->root().place().position - magnet->root().place().position;
            const f32 away = way.x * way.x + way.z * way.z + way.y * way.y;
            if (!best || away < least) best = each.get(), least = away;
        }
        return best;
    }

    void attract() {  // 0xd51d0
        if (!there()) {
            track(false);
            if (Pack* next = nearest()) car = next, stage = Car::Followed, track(true);
            return;
        }
        const Shared& s = data();
        const physics::Pose own = magnet->root().place(), its = car->root().place();
        physics::Frame& root = *car->root().body;
        if (stage == Car::Followed) {
            if (!(physics::squared(own.position - its.position) <= near)) return;
            stage = Car::Pulled;
            car->notes.get<OnMagnet>().on = true;
            endFlight(*car);
        } else if (stage == Car::Pulled) {
            const V3 at = point(own, s.carAt), way = at - its.position;
            if (physics::squared(way) <= sticks) return attach({at, its.turn});
            funcs::dampen(*world.space, root, {s.damping, s.damping, s.damping}, {s.damping, s.damping, s.damping});
            const V3 turn = physics::axisAngle(physics::turnOver(its.turn, turned(its.turn, own.turn)));
            const physics::FrameData& body = physics::wholeBody(root);
            world.space->push(root, {way * (static_cast<double>(body.bundledMass) * s.pull), turn * (static_cast<double>(body.bundledInertia) * s.pull)});
        } else if (stage == Car::Hangs) {
            using Control = physics::CarControl;
            if (funcs::Car* one = funcs::carOf(*car)) one->takeOver(0.1f, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        }
    }
    physics::Q4 turned(const physics::Q4&, const physics::Q4& own) const { return physics::bringZ(rotate(own, data().looks)); }

    void attach(physics::Pose place) {  // 0xd4550
        const Shared& s = data();
        stage = Car::Hangs;
        track(false);
        place.turn = turned(place.turn, magnet->root().place().turn);
        car->setPlace(place);
        const physics::Pose own = magnet->root().place();
        car->attachLater(magnet->root(), {pointBack(own, place.position), physics::turnFromTo(own.turn, place.turn)});
        world.after(s.holds, {[](World&, Object* object, int) {  // 0xd4300
                                  auto& self = *static_cast<Crane*>(object);
                                  if (self.packInactive) return;
                                  self.goes(Does::Swings, self.dropsWay, self.data().swings);
                                  self.world.send(self.data().dropping, &self, self.frame.get());
                              },
                              this, 0});
        world.send(data().attach, this, &pack()->rootPack()->root());
        world.shakePad(car.get(), s.shake.x, s.shake.y, s.shake.z, 5);
    }

    void follow() {  // 0xd4f30: the magnet swings to the car
        const Shared& s = data();
        if (stage == Car::Hangs) return;
        if ((stage == Car::None || stage == Car::Followed) && static_cast<double>(world.time()) - activeSince > s.active) {
            switchOff();
            track(false);
            return;
        }
        if (!there()) return;
        const physics::Pose own = magnet->root().place();
        const V3 way = car->root().place().position - own.position;
        V3 ahead = way;
        physics::normalize(ahead);
        const V3 turn = cross(ahead, rotate(own.turn, s.looks));
        physics::Frame& root = *magnet->root().body;
        const physics::FrameData& body = physics::wholeBody(root);
        const double by = s.follows, mass = body.bundledMass, inertia = body.bundledInertia;
        const f32 x = -turn.x * by, y = -turn.y * by, wy = way.y * by, wz = way.z * by;
        world.space->push(root, {{way.x * by * mass, wy * mass, wz * mass}, {x * inertia, y * inertia, -turn.z * by * inertia}});
    }

    void stopMagnet() {  // 0xd3ff0: over the crusher
        const Shared& s = data();
        physics::Frame& root = *magnet->root().body;
        funcs::dampen(*world.space, root, {s.stillDamping, s.stillDamping, s.stillDamping}, {s.stillDamping, s.stillDamping, s.stillDamping});
        const V3 at = magnet->root().place().position;
        const double mass = physics::wholeBody(root).bundledMass;
        const f32 x = drops.x - at.x, y = f32(drops.y - at.y) * s.still;
        world.space->push(root, {{x * s.still * mass, y * mass, 0}, {}});
    }
};

}  // namespace

RERUN_FUNC(jh_GiantMagnetCrane, Shared, Crane);

}  // namespace rerun::world
