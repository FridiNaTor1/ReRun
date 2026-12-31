// Swallows what touches it and spits it out at another pod: the teleporters, and the train's tunnel. The camera may go along the pack's paths.
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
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
    int32_t group = 0;                       // +34: of the targets (jh_DumbTarget) that stand at the pods
    int32_t accessSensor = 0;                // +38: below 1: any shape
    int32_t denialSensor = 0;                // +3c: what touches it is not taken
    float pullTime = 0, waitTime = 0;        // +40, +44
    float teleportTime = 0, receiveTime = 0; // +48, +4c
    bool keepsCarSpeed = false, keepsOtherSpeed = false;  // +54, +55
    bool onlyCars = false;                   // +56
    bool turnsOut = false;                   // +57: leaves along the other pod's x axis
    float leastSpeed = 0;                    // +58: then
    bool holdsCamera = false;                // +5c: before and after
    V3 cameraAtExit;                         // +60: seen from the pack
    float cameraStill = 0;                   // +6c
    float cameraPart = 0;                    // +70: how much of the way the camera goes
    float shove = 0;                         // +74: away from a car that is about to come out
    V3 rumble;                               // +78: strong, weak, seconds
    MessageList sendOther, sendCar, getOther, getCar;  // +84, +8c, +94, +9c
    void load(Fields& f) override {
        float denyReentry = 0;  // +50: nothing reads it
        f("m1_teleportPodGroupId", group), f("m1_accessCollisionId", accessSensor), f("m1_denialCollisionId", denialSensor);
        f("m1_pullInTime", pullTime), f("m1_waitTime", waitTime), f("m1_teleportTime", teleportTime), f("m1_receiveTime", receiveTime);
        f("m1_denyReentryTime", denyReentry), f("m1_maintainCarVelocity", keepsCarSpeed), f("m1_maintainOtherVelocity", keepsOtherSpeed);
        f("m1_onlyCars", onlyCars), f("m1_forceExitDir", turnsOut), f("m1_minForcedExitSpeed", leastSpeed);
        f("m1_cameraHoldWhileInContact", holdsCamera), f("m1_cameraExitHoldLc", cameraAtExit), f("m1_cameraExitStunTime", cameraStill);
        f("m1_cameraTravelPercent", cameraPart), f("m1_pushAccel", shove), f("m1_teleportRumble", rumble);
        f("m1_teleportOtherMsgs", sendOther), f("m1_teleportCarMsgs", sendCar), f("m1_receiveOtherMsgs", getOther), f("m1_receiveCarMsgs", getCar);
    }
};

class TeleportPod final : public Func {
public:
    using Func::Func;

    void load(Fields& f) override {
        f("m0_teleportToNumber", toNumber_);
        f("m0_teleportOtherMsgs", sendOther_), f("m0_teleportCarMsgs", sendCar_), f("m0_receiveOtherMsgs", getOther_), f("m0_receiveCarMsgs", getCar_);
    }

    void packActive(bool active) override {  // 0xc1f80
        if (active) return;
        ready_ = false;
        other_ = {};
        guests_.clear();
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) world.after(world.stepLength(), {[](World&, Object* self, int) { static_cast<TeleportPod*>(self)->begin(); }, this, 0});
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {  // 0xc2630
        if (!ready_) return physics::Answer::Go;
        const bool denied = data().denialSensor > 0 && funcs::isSensor(data().denialSensor, contact);
        if (!denied && data().accessSensor > 0 && !funcs::isSensor(data().accessSensor, contact)) return physics::Answer::Go;
        Pack& pack = *contact.other->pack->owner;
        if (pack.kind() == 4 || pack.rootPack() != &pack || (pack.kind() != 6 && data().onlyCars)) return physics::Answer::Ignore;
        if (denied) {
            for (Guest& guest : guests_)
                if (guest.pack.get() == &pack) guest.denied = guest.touches = true;
            return physics::Answer::Ignore;
        }
        bool known = false;
        for (Guest& guest : guests_) {
            const Pack* there = guest.pack.get();
            if (there == &pack) {
                guest.touches = known = true;
            } else if (there && there->kind() == 6 && guest.state >= State::Arrives) {
                shove(pack, *there);
                return physics::Answer::Ignore;
            }
        }
        if (!known) {  // 0xc23b0
            Guest guest;
            guest.pack = &pack;
            guest.since = world.time();
            guest.from = pack.root().place().position;
            guest.to = worldPoint();
            guest.touches = guest.denied = true;
            guest.camera = world.cameraOf(&pack);
            guests_.push_back(guest);
        }
        return physics::Answer::Ignore;
    }

    void step() override {  // 0xc1ff0
        if (!ready_) return;
        for (size_t i = guests_.size(); i-- > 0;) {
            if (i >= guests_.size()) continue;  // a message made the pod leave
            const Ref<Pack> pack = guests_[i].pack.get();
            if ((!pack || !pack->active || !goOn(guests_[i], *pack)) && i < guests_.size()) guests_.erase(guests_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_);
        for (const Guest& g : guests_) h.add(static_cast<uint32_t>(g.state)), h.add(g.pack), h.add(g.since), h.add(g.touches), h.add(g.denied), h.add(g.speed.linear);
    }
    void drop() override {
        Func::drop();
        guests_.clear();
        other_ = {};  // two pods hold each other's memory
    }

private:
    enum class State : uint32_t { Touches = 1, Pulled, Waits, Travels, Left, Arrives, Free };
    struct Guest {                       // 0x58 bytes
        State state = State::Touches;    // +0
        Weak<Pack> pack;                 // +4
        float since = 0;                 // +8
        V3 from, to;                     // +c, +18
        physics::Motion speed;           // +24: with which it came
        bool touches = false;            // +40: since the last step
        bool denied = false;             // +41
        Ref<Camera> camera;              // +44
        float wayFrom = 0, wayTo = 0;    // +48, +4c: of the camera, parts of all paths
        float wayBegan = 0, wayTime = 0; // +50, +54
    };

    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& ours() { return static_cast<Shared&>(*shared); }

    void begin() {  // 0xc11a0
        if (packInactive) return;
        ready_ = true;
        const Func* target = funcs::findTarget(world, data().group, toNumber_);
        other_ = target ? dynamic_cast<TeleportPod*>(target->pack()->find("jh_TeleportPod", false)) : nullptr;
        if (auto* way = dynamic_cast<PathController*>(pack()->find("jh_PathController", false))) way_ = way;
    }

    void shove(Pack& comer, const Pack& there) {
        const V3 &a = there.root().place().position, &b = comer.root().place().position;
        V3 way{static_cast<double>(b.x) - a.x, static_cast<double>(b.y) - a.y, 0};
        if (way.x * way.x + way.y * way.y == 0.0) {
            way.x = world.random.next() * static_cast<double>(6.10370189e-05f) - 1.0;
            way.y = world.random.next() * static_cast<double>(6.10370189e-05f) - 1.0;
        }
        physics::normalize(way);
        physics::Frame& root = *comer.root().body;
        world.space->push(root, {way * (static_cast<double>(data().shove) * physics::wholeBody(root).bundledMass), {}});
    }

    // False: done with this one
    bool goOn(Guest& guest, Pack& pack) {
        const float so = static_cast<float>(static_cast<double>(world.time()) - guest.since);
        Camera* camera = guest.camera.get();
        switch (guest.state) {
            case State::Touches:
                if (data().holdsCamera && camera) camera->goTo(camera->place.position, nullptr, true, 3);
                if (!guest.denied && guest.touches) {
                    take(guest, pack);
                    return true;
                }
                guest.denied = false;
                return std::exchange(guest.touches, false);
            case State::Pulled:
                holdStill(pack), keepCamera(camera);
                if (data().pullTime <= so) swallow(guest, pack);
                else pull(guest, pack);
                return true;
            case State::Waits:
                holdStill(pack), keepCamera(camera);
                if (data().waitTime <= so) travel(guest, pack);
                return true;
            case State::Travels:
                holdStill(pack), leadCamera(guest);
                if (data().teleportTime <= so) pass(guest, pack);
                return true;
            case State::Left:
            case State::Free:
                if (data().holdsCamera && camera) camera->goTo(point(pack.root().place(), data().cameraAtExit), nullptr, false, 3);
                if (!guest.touches || guest.denied) {
                    if (camera) camera->standStillFor(data().cameraStill, 1);
                    return false;
                }
                guest.touches = guest.denied = false;
                return true;
            case State::Arrives:
                keepCamera(camera);
                if (data().receiveTime <= so) letGo(guest, pack);
                return true;
        }
        return true;
    }

    static void holdStill(Pack& pack) {  // 0xbcfc0
        pack.setSpeed({});
        steer(pack, {});
    }
    static void steer(Pack& pack, const physics::Motion& speed) { physics::jointOf(*pack.root().body).steer(&speed.linear.x, 9); }
    static void keepCamera(Camera* camera) {  // 0xc0c20
        if (camera) camera->goTo(camera->place.position, &camera->lookAt, false, 2);
    }

    void take(Guest& guest, Pack& pack) {  // 0xc0c80
        guest.state = State::Pulled;
        guest.since = world.time();
        guest.from = pack.root().place().position;
        guest.to = worldPoint();
        guest.touches = false;
        guest.speed = pack.root().speed();
        using Control = physics::CarControl;
        if (funcs::Car* car = funcs::carOf(pack)) car->takeOver(1e6f, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        pack.setDamage(4, this->pack()->rootPack());
        pack.standAside(true);
        world.shakePad(&pack, data().rumble.x.value(), data().rumble.y.value(), data().rumble.z.value(), 8);
    }

    void pull(const Guest& guest, Pack& pack) {  // 0xc1270
        const f32 part = std::clamp(static_cast<double>(f32((static_cast<double>(world.time()) - guest.since) / data().pullTime)), 0.0, 1.0);
        const V3 &a = guest.from, &b = guest.to;
        const f32 x = (static_cast<double>(b.x) - a.x) * part, z = static_cast<double>(f32(static_cast<double>(b.z) - a.z)) * part;
        physics::Pose place = pack.root().place();
        place.position.x = static_cast<double>(x) + a.x;
        place.position.y = (static_cast<double>(b.y) - a.y) * part + a.y;
        place.position.z = static_cast<double>(z) + a.z;
        pack.setPlace(place, false);
    }

    void say(MessageList& common, MessageList& mine) {  // from what the pod hangs on
        const Delivery delivery{worldPlace(), {}};
        Frame& root = pack()->rootPack()->root();
        world.send(common, this, &root, &delivery);
        world.send(mine, this, &root, &delivery);
    }

    void swallow(Guest& guest, Pack& pack) {  // 0xc0ea0
        pack.hidden = true;
        guest.since = world.time();
        guest.state = State::Waits;
        if (pack.kind() == 6) say(ours().sendCar, sendCar_);
        else say(ours().sendOther, sendOther_);
    }

    void travel(Guest& guest, const Pack& pack) {  // 0xc1630
        guest.state = State::Travels;
        guest.since = world.time();
        guest.camera = {};
        const PathController* way = way_.get();
        Camera* camera = world.cameraOf(&pack);
        if (!way || !camera || !way->ready || !other_) return;  // without the last two the original falls over
        guest.camera = camera;
        guest.wayBegan = world.time();
        guest.wayTime = data().teleportTime;
        guest.wayFrom = way->partOfAll(way->nearest(camera->place.position));
        guest.wayTo = way->partOfAll(way->nearest(other_->worldPoint()));
        if (way->round && guest.wayTo < guest.wayFrom) guest.wayTo = static_cast<float>(guest.wayTo + 1.0);
    }

    void leadCamera(const Guest& guest) {  // 0xc1930
        PathController* way = way_.get();
        Camera* camera = guest.camera.get();
        if (!way || !way->acts() || !way->ready || !camera) return;
        const f32 done = (static_cast<double>(world.time()) - guest.wayBegan) / guest.wayTime;
        const float part = std::max(done.value() < data().cameraPart ? done.value() : data().cameraPart, 0.0f);
        f32 at = (static_cast<double>(guest.wayTo) - guest.wayFrom) * part + guest.wayFrom;
        if (at > 1.0f) at = at - 1.0;
        way->seek(at.value());
        const physics::Pose place = way->place();
        const V3 ahead = physics::axisX(place.turn);
        V3 look;
        look.x = ahead.x * 5.0 + place.position.x;
        look.y = ahead.y * 5.0 + place.position.y;
        look.z = static_cast<double>(f32(ahead.z * 5.0)) + place.position.z;
        camera->goTo(place.position, &look, false, 2);
    }

    void pass(Guest& guest, Pack& pack) {  // 0xc1850
        const Ref<TeleportPod> other = other_.get();
        if (!other) return;  // the original falls over it
        guest.state = State::Left;
        physics::Pose place = other->worldPlace();
        if (!data().turnsOut) place = {other->worldPoint(), pack.root().place().turn};
        pack.setPlace(place);
        other->arrive(guest, pack);
    }

    void arrive(Guest guest, Pack& pack) {  // 0xc24a0, its vtable +20
        guest.state = State::Arrives;
        guest.since = world.time();
        guests_.push_back(guest);
        pack.hidden = false;
        if (pack.kind() == 6) say(ours().getCar, getCar_);
        else say(ours().getOther, getOther_);
    }

    void letGo(Guest& guest, Pack& pack) {  // 0xc13c0
        guest.state = State::Free;
        if (funcs::Car* car = funcs::carOf(pack)) car->takeOver(0, 2, 0);
        pack.standAside(false);
        if (pack.kind() == 6 ? data().keepsCarSpeed : data().keepsOtherSpeed) {
            if (data().turnsOut) {
                const V3& came = guest.speed.linear;
                const double length = std::sqrt(static_cast<double>(came.x) * came.x + static_cast<double>(came.y) * came.y + static_cast<double>(came.z) * came.z);
                const f32 speed = length > data().leastSpeed ? length : static_cast<double>(data().leastSpeed);
                steer(pack, {physics::axisX(worldPlace().turn) * static_cast<double>(speed), {}});
            } else {
                pack.setSpeed(guest.speed);
            }
        }
        pack.setDamage(0);
    }

    int32_t toNumber_ = 0;                                  // +14
    MessageList sendOther_, sendCar_, getOther_, getCar_;   // +18, +20, +28, +30
    bool ready_ = false;                                    // +38
    std::vector<Guest> guests_;                             // +3c
    Weak<TeleportPod> other_;                               // +40
    Weak<PathController> way_;                              // +44: of its own pack, stays when the pack leaves
};

}  // namespace

RERUN_FUNC(jh_TeleportPod, Shared, TeleportPod);

}  // namespace rerun::world
