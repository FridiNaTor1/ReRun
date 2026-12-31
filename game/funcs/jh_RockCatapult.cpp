// DS4's rock catapults (0xd37a0): a car drives onto the low end, a rock falls from a tilting board onto the high one, and the car flies to a given
// place. Nothing falls: car and rock hang on their boards until these are at their ends.
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/moves.h"
#include "funcs/throw.h"
#include "funcs/weapon.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    struct Board {
        int32_t frame = 0, signal = 0;       // top: +48, +78, bottom: +4c, +7c
        float tilts = 0, comesBack = 0;      // +5c, +60; +64, +68: seconds
        float ready = 0, tilted = 0;         // +80, +84; +88, +8c
        MessageList tilting, comingBack;     // +9c, +a4; +ac, +b4
    };
    std::string rock;                        // +34
    V3 rockAt;                               // +3c: where a new one is made, from the pack
    int32_t bottomSensor = 0, sensor = 0;    // +50, +54: what the rock meets and the car
    float near = 0;                          // +58
    std::array<Board, 2> boards;             // the rock's, the car's
    float longest = 0;                       // +6c: it lets the car go if no rock has come by then
    bool wholeFlight = false;                // +70
    float helpless = 0;                      // +74: seconds, else
    float keepsOff = 0;                      // +90
    physics::SpringGains grows;              // +94
    MessageList launches;                    // +bc
    void load(Fields& f) override {
        Board &top = boards[0], &bottom = boards[1];
        float way = 0, speed = 0;
        f("m1_rockPid", rock), f("m1_rockAttachLc", rockAt), f("m1_topFrameId", top.frame), f("m1_bottomFrameId", bottom.frame);
        f("m1_bottomSensorId", bottomSensor), f("m1_launchSensorId", sensor), f("m1_attachRadius", near);
        f("m1_topTiltTime", top.tilts), f("m1_topResetTime", top.comesBack), f("m1_bottomTiltTime", bottom.tilts), f("m1_bottomResetTime", bottom.comesBack);
        f("m1_launchTimeOut", longest), f("m1_disableControlForLaunchTime", wholeFlight), f("m1_disableControlTime", helpless);
        f("m1_topTiltSignalId", top.signal), f("m1_bottomTiltSignalId", bottom.signal);
        f("m1_topReadyAngle", top.ready), f("m1_topTiltedAngle", top.tilted), f("m1_bottomReadyAngle", bottom.ready), f("m1_bottomTiltedAngle", bottom.tilted);
        f("m1_denyReattachTime", keepsOff), f("m1_rockReflateKs", way), f("m1_rockReflateKd", speed), grows = {way, speed};
        f("m1_startTopTiltMsgs", top.tilting), f("m1_startTopResetMsgs", top.comingBack);
        f("m1_startBottomTiltMsgs", bottom.tilting), f("m1_startBottomResetMsgs", bottom.comingBack), f("m1_launchCarMsgs", launches);
    }
};

struct RockCatapult final : Func {
    using Func::Func;
    enum class Does : uint32_t { Waits = 1, Tilts, ComesBack };
    struct Board {
        Does does = Does::Waits;      // +4
        float from = 0, to = 0;       // +8, +c
        float since = 0, seconds = 0; // +10, +14
        Weak<Frame> frame;            // +58, +5c
    };
    struct KeptOff {
        Weak<Pack> car;
        float since = 0, seconds = 0;
    };
    V3 target;                       // +14
    float speed = 20;                // +20: along the ground
    bool on = false;                 // +24
    std::array<Board, 2> boards;     // +28, +40: the rock's, the car's
    Weak<Pack> car, rock;            // +60, +64
    std::vector<KeptOff> keptOff;    // +68
    physics::f32 near;               // +6c: squared

    void load(Fields& f) override { f("m0_targetGc", target), f("m0_horizontalLaunchSpeed", speed); }
    void drop() override { keptOff.clear(), car = {}, rock = {}, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(car), h.add(rock);
        for (const Board& b : boards) h.add(static_cast<uint32_t>(b.does)), h.add(b.from), h.add(b.to), h.add(b.since), h.add(b.seconds);
        for (const KeptOff& k : keptOff) h.add(k.car), h.add(k.since), h.add(k.seconds);
    }

    void packActive(bool active) override {
        if (active) world.after(0, {[](World&, Object* self, int) { static_cast<RockCatapult*>(self)->begin(); }, this, 0});
        else on = false;
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (!on) return physics::Answer::Go;
        const Shared& s = data();
        Pack& other = *c.other->pack->owner;
        Pack& hit = *c.frame->pack->owner->rootPack();
        if (&hit != pack()->rootPack()) {  // the car on its way: it flies until it meets something that stands fast
            if (other.kind() != 1 || other.root().body->joint->ways() != 0) return physics::Answer::Go;
            listenTo(hit, false);
            hit.notes.get<CanFly>().on = false;
            return physics::Answer::Go;
        }
        if (funcs::isSensor(s.sensor, c)) {
            if (other.kind() == 6) {
                const CanFly* flies = other.notes.find<CanFly>();
                const V3 at = worldPoint(), there = other.root().place().position;
                const double x = static_cast<double>(there.x) - at.x, y = static_cast<double>(there.y) - at.y, z = static_cast<double>(there.z) - at.z;
                if (!(flies && flies->on) && z * z + x * x + y * y <= near && boards[0].does == Does::Waits && boards[1].does == Does::Waits) take(other);
            }
            Func::contact(c);
            return physics::Answer::Ignore;
        }
        if (funcs::isSensor(s.bottomSensor, c) && &other == rock.get()) {
            hang(other, *c.frame->owner);
            tilt(1);
            comeBack(0);
        }
        return Func::contact(c);
    }

    void step() override {
        if (!on) return;
        for (const size_t which : {0, 1}) {  // 0xd32c0
            const Board& board = boards[which];
            float part = 1;
            if (board.seconds > 0) part = std::clamp(static_cast<float>((static_cast<double>(world.time()) - board.since) / board.seconds), 0.0f, 1.0f);
            const int32_t signal = data().boards[which].signal;
            pack()->setSignal(signal >= 0 && signal <= 3 ? signal + 1 : 0, static_cast<float>((static_cast<double>(board.to) - board.from) * part + board.from));
            if (part < 1) continue;
            if (board.does == Does::Tilts && which == 1) comeBack(1);  // the other waits until the rock is down
            else if (board.does == Does::ComesBack) wait(which);
        }
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared::Board& ofAll(size_t which) const { return static_cast<Shared&>(*shared).boards[which]; }
    void tell(MessageList& list) { world.send(list, this, &pack()->rootPack()->root()); }

    static void hang(Pack& what, Frame& on) {  // 0x1dc4d0 with 0x1b73f0
        const physics::Pose own = on.place(), place = what.root().place();
        what.attachLater(on, {pointBack(own, place.position), physics::turnFromTo(own.turn, place.turn)});
    }
    void go(size_t which, Does does, float from, float to, float seconds) {
        Board& board = boards[which];
        board.does = does, board.from = from, board.to = to, board.since = world.time(), board.seconds = seconds;
    }

    void begin() {  // 0xd2fc0
        if (packInactive) return;
        on = true;
        for (const size_t which : {0, 1}) {
            const int32_t number = data().boards[which].frame;
            const Func* marks = pack()->inSlot(static_cast<uint8_t>(number >= 0 && number <= 3 ? number + 9 : 0));
            boards[which].frame = marks->frame.get();
        }
        near = static_cast<double>(data().near) * data().near;
        wait(0), wait(1);
    }

    void wait(size_t which) {  // 0xd2e30
        const float ready = data().boards[which].ready;
        go(which, Does::Waits, ready, ready, -1);
        if (which == 0) newRock();
    }

    void newRock() {  // 0xd2c60
        if (rock && rock->active) {
            Frame& root = rock->root();
            rock->hurt(root, 1, nullptr, nullptr, root.place().position, {0, 0, -1});
            rock = {};
        }
        physics::Pose place = pack()->rootPack()->root().place();
        place.position = physics::point(place, data().rockAt);
        const Ref<Pack> made = funcs::throwBatch(world, data().rock, place, {});
        if (!made) return;
        hang(*made, *boards[0].frame);
        if (physics::SoftBody* soft = world.space->softBodies().bend(*made->root().body)) {  // it grows
            soft->scale({});
            if (soft->priority < 3) soft->priority = 2, soft->setForce(data().grows);
        }
        rock = made.get();
    }

    void tilt(size_t which) {  // 0xd3410
        Shared::Board& s = ofAll(which);
        go(which, Does::Tilts, s.ready, s.tilted, s.tilts);
        tell(s.tilting);
        if (which == 1) world.forget(this, letGo);
        else if (rock && rock->active) rock->detachLater(false);
    }

    void comeBack(size_t which) {  // 0xd30c0
        Shared::Board& s = ofAll(which);
        go(which, Does::ComesBack, s.tilted, s.ready, s.comesBack);
        tell(s.comingBack);
        if (which == 0 || !car || !car->active) return;
        car->detachLater(false);
        world.after(0.03f, {[](World&, Object* self, int) { static_cast<RockCatapult*>(self)->shoot(); }, this, 0});
    }

    static void letGo(World&, Object* object, int) {  // 0xd31f0: no rock has come
        auto& self = *static_cast<RockCatapult*>(object);
        if (self.packInactive) return;
        if (self.car && self.car->active) self.car->detachLater(false), self.car = {};
        self.comeBack(0);
    }

    void take(Pack& other) {  // 0xd3510
        for (size_t i = keptOff.size(); i-- > 0;) {
            if (!(static_cast<double>(world.time()) - keptOff[i].since < keptOff[i].seconds)) keptOff.erase(keptOff.begin() + static_cast<std::ptrdiff_t>(i));
            else if (keptOff[i].car.get() == &other) return;
        }
        const Shared& s = data();
        world.after(s.longest, {letGo, this, 0});
        hang(other, *boards[1].frame);
        car = &other;
        tilt(0);
        keptOff.push_back({&other, world.time(), s.keepsOff});
        if (Camera* camera = world.cameraOf(&other)) {
            camera->speed = camera->turning = {};
            camera->standStillFor(s.longest, 1);
        }
    }

    void shoot() {  // 0xd2e90
        const Ref<Pack> it = car.get();
        if (packInactive || !it) return;
        const Shared& s = data();
        const float time = funcs::throwTo(world, *it, target, speed);
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(*it))
            its->takeOver(s.wholeFlight ? time : s.helpless, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer | Control::kEndsOnGround);
        it->notes.get<CanFly>().on = true;
        listenTo(*it, true);
        world.space->ignore(*it->body, *pack()->body, time);
        if (Camera* camera = world.cameraOf(it.get())) camera->standStillFor(0, 1);
        car = {};
        tell(static_cast<Shared&>(*shared).launches);
    }
};

}  // namespace

RERUN_FUNC(jh_RockCatapult, Shared, RockCatapult);

}  // namespace rerun::world
