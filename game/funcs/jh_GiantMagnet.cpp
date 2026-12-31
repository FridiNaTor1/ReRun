// DS1's magnet (0xdcf20): told to, it pulls the first car of the race near it, holds it, turns and drops it somewhere else.
#include <cmath>

#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/match_parts.h"
#include "funcs/throw.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

V3 normalised(V3 way) { return physics::normalize(way), way; }

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> sticks, releases, begins, ends;   // +34 to +4c: sounds
    float turns = 0, pulls = 0, orients = 0;      // +54, +58, +5c
    float waits = 0;                              // +60: with the car, before it turns
    float sparkle = 0;                            // +64: how fast they fly
    int32_t sparkles = 0;                         // +68: so many each time
    std::string spark;                            // +6c
    V3 shake;                                     // +74
    MessageList on, off, stick, release, swing;   // +80 to +a0
    void load(Fields& f) override {
        f("m1_stickSound", sticks), f("m1_releaseSound", releases), f("m1_onSound", begins), f("m1_offSound", ends);
        f("m1_magnetTurnSpeed", turns), f("m1_pullSpeed", pulls), f("m1_orientSpeed", orients), f("m1_delayTime", waits);
        f("m1_sparkleSpeed", sparkle), f("m1_sparkleDensity", sparkles), f("m1_sparklePid", spark), f("m1_stickRumble", shake);
        f("m1_onMsgs", on), f("m1_offMsgs", off), f("m1_stickMsgs", stick), f("m1_releaseMsgs", release), f("m1_swingMsgs", swing);
    }
};

struct GiantMagnet final : Func {
    using Func::Func;
    enum class Does : uint32_t { Nothing, Waits, Pulls, Holds, Turns, GoesBack };
    V3 middle;                         // +14: of where it takes cars from, in the world
    float reachX = 10, reachY = 10;    // +20, +24
    V3 cameraAt{0, 15, 5};             // +28: from the pack
    V3 drops;                          // +34: turns until it looks there
    Does does = Does::Nothing;         // +40
    Weak<Func> race;                   // +44
    Weak<Pack> car;                    // +48
    bool on = false;                   // +4c
    physics::Q4 rest;                  // +50
    float since = 0;                   // +60

    void load(Fields& f) override {
        f("m0_areaEffectCenter", middle), f("m0_areaEffectX", reachX), f("m0_areaEffectY", reachY), f("m0_cameraStuckPosition", cameraAt);
        f("m0_dropCarPosition", drops);
    }
    void drop() override { race = nullptr, car = nullptr, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(static_cast<uint32_t>(does)), h.add(car), h.add(on), h.add(since);
    }

    void runs(bool active) override {
        if (!active) on = false;
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned)
            world.after(0, {[](World&, Object* self, int) { static_cast<GiantMagnet*>(self)->begin(); }, this, 0});
        else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0 && (world.setup.rules.overdrive() ? choose(delivery) : find())) {
            if (Camera* camera = world.cameraOf(car.get())) camera->goTo(point(root().place(), cameraAt), nullptr, false, 2);
            play(data().begins);
            tell(data().on);
            does = Does::Pulls;
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const bool its = c.other->pack->owner->rootPack() == car.get();
        if (its && does == Does::Pulls) stick();
        const physics::Answer answer = Func::contact(c);
        return its ? physics::Answer::Stop : answer;
    }

    void step() override {  // 0xdc850
        if (!on) return;
        const bool there = car && car->active;
        switch (does) {
        case Does::Nothing:
        case Does::Waits: break;
        case Does::Pulls:
            if (!there) return end();
            if ((world.ticks() & 3) == 0) sparkles();
            turnTo(car->root().place().position);
            pull();
            break;
        case Does::Holds:
            if (!there) return end();
            carry();
            if (static_cast<double>(data().waits) + since > world.time()) return;
            does = Does::Turns;
            tell(data().swing);
            break;
        case Does::Turns:
            if (!there) return end();
            if (!(turnTo(drops) < 0.05f)) return carry();
            end();
            tell(data().swing);
            break;
        case Does::GoesBack:  // 0xdc610
            if (turn(physics::axisAngle(physics::turnOver(arm().pose.turn, rest))) < 0.05f) does = Does::Waits, stopArm();
            break;
        }
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }
    Frame& root() const { return pack()->rootPack()->root(); }
    physics::Frame& arm() const { return *root().body->children.front(); }
    void tell(MessageList& list) { world.send(list, this, &root()); }
    void play(const Ref<Object>& sound) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }

    void begin() {  // 0xdc480
        if (packInactive) return;
        on = true;
        race = findInWorld(world, "race_rookie");
        rest = arm().pose.turn;
        does = Does::Waits;
    }

    bool takes(Pack& one) {
        const V3 at = one.root().place().position;
        if (!(std::fabs(static_cast<double>(at.x) - middle.x) <= reachX && std::fabs(static_cast<double>(at.y) - middle.y) <= reachY)) return false;
        car = &one;
        return true;
    }
    bool find() {  // 0xdcd50: in a race the first one, else any
        if (const auto* gates = dynamic_cast<const GateKeeper*>(race.get()); gates && world.setup.mode == pita::GameMode::Race) {
            for (Pack* one : gates->order())
                if (takes(*one)) return true;
            return false;
        }
        for (const Ref<Pack>& one : world.active)
            if (one->kind() == 6 && takes(*one)) return true;
        return false;
    }

    // PS2 0x2f5d70. Who set it off is taken first, but not in a gate race: there it takes any other. Else the one furthest inside.
    bool choose(const Delivery& delivery) {
        car = nullptr;
        const Pack* by = delivery.from && delivery.from->pack->driven ? delivery.from->pack.get() : nullptr;
        float best = 0;
        for (const Ref<Pack>& one : world.active) {
            if (!one->driven || !one->isRoot()) continue;
            const V3 at = one->root().place().position;
            const float over = std::fabs(at.x.value() - middle.x.value()) + std::fabs(at.y.value() - middle.y.value()) - reachX - reachY;
            if (!(over <= 0)) continue;
            if (one.get() == by) {
                if (world.setup.mode == pita::GameMode::Race) continue;
                car = one.get();
                return true;
            }
            if (!car || over < best) car = one.get(), best = over;
        }
        return static_cast<bool>(car);
    }

    void stick() {  // 0xdc710
        const Shared& s = data();
        does = Does::Holds, since = world.time();
        funcs::holdStill(*car);
        stopArm();
        play(s.sticks);
        tell(data().stick);
        if (!world.setup.rules.overdrive()) car->setDamage(2, pack());  // PS2 0x2f6990 leaves it whole
        world.shakePad(car.get(), s.shake.x, s.shake.y, s.shake.z, 5);
    }

    void end() {
        stopArm();
        if (car && car->active) {  // 0xdc140
            world.space->ignore(*pack()->body, *car->body, 1);
            play(data().releases);
            tell(data().release);
            if (!world.setup.rules.overdrive()) car->setDamage(0, pack());
            car = nullptr;
        }
        play(data().ends);
        tell(data().off);
        does = Does::GoesBack;
    }

    // How far it was, as an angle
    double turn(const V3& way) {
        const double left = std::sqrt(static_cast<double>(way.x) * way.x + static_cast<double>(way.y) * way.y + static_cast<double>(way.z) * way.z);
        const physics::Motion speed{{}, way * static_cast<double>(data().turns)};
        physics::jointOf(*frame->body).steer(&speed.linear.x, 5);
        return left;
    }
    double turnTo(const V3& place) {  // 0xdc500
        const physics::Pose& now = arm().pose;
        V3 way{static_cast<double>(place.x) - now.position.x, static_cast<double>(place.y) - now.position.y, 0};
        physics::normalize(way);
        return turn(physics::axisAngle(physics::turnOver(now.turn, physics::along(way))));
    }
    void stopArm() {  // 0xdc6b0
        const physics::Motion none;
        physics::jointOf(arm()).steer(&none.linear.x, 9);
    }

    void helpless() {
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(*car)) its->takeOver(0.1f, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
    }
    void pull() {  // 0xdbe60
        const Shared& s = data();
        const physics::Pose its = car->root().place();
        const V3 way = normalised(worldPoint() - its.position);
        const physics::Motion speed{way * static_cast<double>(s.pulls), physics::axisAngle(physics::turnOver(its.turn, worldPlace().turn)) * static_cast<double>(s.orients)};
        physics::jointOf(*car->root().body).steer(&speed.linear.x, 5);
        helpless();
    }
    void carry() {  // 0xdbfb0
        physics::Pose place = worldPlace();
        const V3 speed = worldSpeed().linear;
        const double seconds = world.stepLength();
        place.position = {speed.x * seconds + place.position.x, speed.y * seconds + place.position.y, static_cast<double>(physics::f32(speed.z * seconds)) + place.position.z};
        car->setPlace(place);
        const physics::Motion none;
        physics::jointOf(*car->root().body).steer(&none.linear.x, 9);
        helpless();
    }

    void sparkles() {  // 0xdc390, 0xdc1e0: out of a ring before it
        const Shared& s = data();
        for (int i = 0; i < s.sparkles; i++) {
            const double angle = world.random.next() * static_cast<double>(0.00019175345f);
            const V3 from{physics::cosine(angle) * 2, physics::sine(angle) * 2, -1};
            const Ref<Pack> one = world.makeBatch(s.spark);
            if (!one) continue;
            const physics::Pose own = worldPlace();
            one->setPlace({point(own, from), {}});
            V3 way = normalised(-physics::axisZ(own.turn));
            way = way * static_cast<double>(s.sparkle);
            way.x = static_cast<double>(way.x) + way.x;  // so in the original
            one->setSpeed({way, {}});
            one->activate();
        }
    }
};

}  // namespace

RERUN_FUNC(jh_GiantMagnet, Shared, GiantMagnet);

}  // namespace rerun::world
