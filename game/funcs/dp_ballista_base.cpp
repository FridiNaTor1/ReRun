// The ballista of the castle. A car that drives onto its stage is held there behind the bow, lifted up and turns and tilts the whole thing with its
// driver's stick; each trigger shoots an arrow (dp_harpoon) and the next one lies on the string a moment later. It ends when the driver wants out, after
// ten seconds without a shot, and for the computer after so many arrows; then the stage flips and throws the car off
#include <algorithm>
#include <cmath>
#include <limits>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/harpoon.h"
#include "funcs/kill_commentary.h"
#include "funcs/later_aim.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/planner.h"
#include "funcs/pull.h"
#include "funcs/wishes.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/number.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

constexpr float kTurn = 6.2831855f;  // 0x27afac

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float range = 0, turnScale = 0;              // +34, +38: nothing asks for these two, nor for `ground`
    float reload = 0;                            // +3c: seconds
    float ground = 0;                            // +40
    std::string arrow, dummy;                    // +44, +4c: what it shoots, and what lies on the string
    float cameraBehind = 0, cameraAbove = 0;     // +54, +58
    int32_t uses = 0;                            // +5c
    Ref<Object> launch, pullBack, twang, stage, flip, turns, tilts;  // +60 to +90; the second and the third are never heard
    void load(Fields& f) override {
        f("m1Range", range), f("m1TurnScale", turnScale), f("m1ReloadTime", reload), f("m1GroundOffset", ground), f("m1Ballista", arrow);
        f("m1DummyBallista", dummy), f("m1CameraDx", cameraBehind), f("m1CameraDz", cameraAbove), f("m1MaxUses", uses), f("m1SoundLaunch", launch);
        f("m1SoundPullBack", pullBack), f("m1SoundTwang", twang), f("m1SoundPlatform", stage), f("m1SoundFlip", flip), f("m1SoundTurn", turns);
        f("m1SoundPitch", tilts);
    }
};

struct Ballista final : Func {
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    float launchSpeed = 0;           // +14
    float flipsTo = 0, flipSpeed = 0;  // +18, +1c: how far away the car lands, and how fast it goes there
    V3 tiltLimit, turnLimit;         // +20, +2c: least and most
    void load(Fields& f) override {
        f("m0LaunchSpeed", launchSpeed), f("m0FlipXOffset", flipsTo), f("m0FlipSpeed", flipSpeed), f("m0PitchLimit", tiltLimit), f("m0TurnLimit", turnLimit);
    }

    void loaded() override { funcs::setKillLines(*pack(), {0x10a, 0, 0, 0}); }
    void packActive(bool active) override {  // 0x8b4b0
        if (!active) screen_ = {}, dummy_ = {}, arrow_ = {}, car_ = {};
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0x8cbd0
        if (message.kind == MessageKind::Spawned) world.after(0, {&start, this, 0});
        else if (message.kind == MessageKind::Command && !(static_cast<const Command&>(message).command & 0xff)) shoot();
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        using physics::Answer;
        Pack& other = *c.other->pack->owner->rootPack();
        if (car_ == &other) return Answer::Stop;
        if (state_ != State::Free || !funcs::isSensor(1, c)) return Answer::Go;
        if (const auto* flies = other.notes.find<CanFly>(); flies && flies->on) return Answer::Go;
        if (world.setup.rules.overdrive() ? !other.driven : !other.active || other.kind() != 6) return Answer::Go;
        leaves_ = false;
        car_ = &other;
        other.setDamage(2);
        const auto shape = world.space->softBodies().shape(*other.root().body);
        height_ = -f32(static_cast<double>(shape->centre.z) - shape->half.z);
        go(State::Lifts);
        return Answer::Stop;
    }

    void step() override {  // 0x8c7b0
        if (!ready_) return;
        load();
        bool held = false;
        if (state_ < State::Lifts || state_ > State::Shoots) {
            const auto back = [&](float& way) {
                const double part = static_cast<double>(world.stepLength()) * way;
                way = static_cast<float>(way - (part + part));
            };
            back(turn_), back(tilt_);
        } else if (Pack* car = car_.get(); !car || !car->active) {
            car_ = {};
            go(State::Free);
        } else {
            if (car->player)
                if (auto* sound = dynamic_cast<MisfireSound*>(screen_.get())) sound->last = static_cast<float>(static_cast<double>(world.time()) + 0.25);
            if (world.setup.rules.overdrive() ? !car->isRoot() : car->damage >= 3) {  // PS2 0x25eb60
                car->setDamage(0);
                car_ = {};
                go(State::Rests);
            } else {
                held = true;
                steer(*car);
            }
        }
        act();
        if (later()) {  // PS2 0x25eb60: springs in place of the signals, faster while somebody sits there
            const float frequency = held ? 6.0f : 3.0f;
            swing(*frame->body, tilt_, frequency), swing(*frame->body->parent, turn_, frequency);
        } else {
            pack()->setSignal(1, turn_), pack()->setSignal(3, tilt_);
        }
    }

    void drop() override { screen_ = {}, dummy_ = {}, arrow_ = {}, car_ = {}, base_ = {}, string_ = {}, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(loaded_), h.add(shoots_), h.add(leaves_), h.add(turn_), h.add(tilt_), h.add(height_), h.add(until_), h.add(uses_);
        h.add(nextTurnSound_), h.add(nextTiltSound_), h.add(static_cast<uint8_t>(state_));
        for (const Timer& t : {time_, reload_}) h.add(t.started), h.add(t.done), h.add(t.ends);
        h.add(dummy_), h.add(arrow_), h.add(car_);
    }

private:
    enum class State : int8_t { Broken = -1, Free, Lifts, Settles, Shoots, Ends, Flips, Rests };
    struct Timer {
        bool started = false, done = false;  // +0, +1
        float ends = 1e6f;                   // +4: 0x49742400

        // False: it runs already
        bool start(const World& world, double seconds) {
            if (started) return false;
            started = true;
            ends = static_cast<float>(static_cast<double>(world.time()) + seconds);
            return true;
        }
        bool over(const World& world) {  // 0x84b80
            if (!done && started && ends < world.time()) done = true;
            return done;
        }
    };
    struct Aim {
        f32 turn, tilt;
        bool sure = false;  // near enough, and it looks there already
        float speed = 0;    // later versions: with which it gets there
    };

    static void start(World& world, Object* object, int) {  // 0x8c5d0
        auto& self = *static_cast<Ballista*>(object);
        if (self.ready_) return;
        self.go(State::Free);
        self.base_ = self.marked(4), self.string_ = self.marked(3);
        if (!self.base_.get() || !self.string_.get()) {
            self.state_ = State::Broken;
            return;
        }
        if (const Ref<Pack> dummy = world.makeBatch(self.data().dummy)) {  // 0x8b190
            self.dummy_ = dummy.get();
            dummy->attachLater(*self.string_, {});
            dummy->hidden = true;
            dummy->standAside(true);
        }
        self.newArrow();
        self.loaded_ = true, self.reload_ = {};
        self.openStage();
        self.uses_ = self.data().uses;
        self.ready_ = true;
        for (const Ref<Pack>& screen : world.activeScreens)
            if (Func* found = screen->find("smoosh_handler", false)) {
                self.screen_ = found;
                break;
            }
    }

    bool later() const { return world.setup.rules.overdrive(); }
    void go(State to) { state_ = to, time_ = {}; }
    static void swing(physics::Frame& part, float to, float frequency) {
        if (part.body->joint != physics::JointKind::Hinge) return;
        physics::MovingJoint& joint = physics::jointOf(part);
        const physics::SpringGains gains = physics::springGains(frequency, 1, {physics::kStepSeconds, physics::kStepRate});
        const f32 push = (to - joint.angles()[0]) * gains.way - joint.speeds()[0] * gains.speed;
        joint.push(&push, 7);
    }

    // ---- Its parts
    template <typename F>
    static physics::Frame* search(physics::Frame& frame, const F& is) {  // it and what is below it
        if (is(*frame.body)) return &frame;
        for (physics::Frame* child : frame.children)
            if (physics::Frame* found = search(*child, is)) return found;
        return nullptr;
    }
    Frame* marked(uint8_t tag) const {  // 0x8c320
        physics::Frame* found = search(*pack()->root().body, [tag](const physics::FrameData& f) { return f.tag == tag; });
        return found ? found->owner : nullptr;
    }
    physics::SoftBody* bow() const {  // 0x8c400
        Frame* bends = marked(8);
        return bends ? &world.space->softBodies().force(*bends->body) : nullptr;
    }
    void hear(const Ref<Object>& sound, const V3& at) const {
        if (const auto* one = as<Resource>(sound.get())) world.hear(*this, {&one->data, at, {}});
    }
    void openStage() {  // 0x8ac80
        Pack& top = *pack()->rootPack();
        top.setSignal(2, 3.5f), top.setSignal(4, 0);
        hear(data().stage, top.root().place().position);
    }
    void shutStage() {  // 0x8acc0
        Pack& top = *pack()->rootPack();
        top.setSignal(2, 0);
        hear(data().stage, top.root().place().position);
    }

    // ---- The arrow
    void newArrow() {  // 0x8b220
        const Ref<Pack> arrow = world.makeBatch(data().arrow);
        if (!arrow) return;
        arrow_ = arrow;
        if (Pack* dummy = dummy_.get()) dummy->hidden = false, dummy->standAside(false);
    }
    void load() {  // 0x8c700
        if (loaded_) {
            if (dummy_.get() && dummy_->active) bend();
            return;
        }
        reload_.start(world, data().reload);
        if (reload_.over(world)) loaded_ = true, newArrow();
        physics::SoftBody* body = bow();  // 0x8c590
        if (body && body->priority < 3) body->priority = 2, body->setSpring(4, 0);
    }
    void bend() {  // 0x8c410: the string goes with the arrow's end
        physics::SoftBody* body = bow();
        if (!body) return;
        if (body->priority < 3) body->priority = 2, body->setSpring(20, 0.25);
        const physics::Pose place = dummy_->root().place();
        const V3 ahead = physics::axisX(place.turn);
        constexpr double kBehind = 6.9f;  // 0x27c1c4
        const f32 x = ahead.x * kBehind, y = ahead.y * kBehind;
        const V3 end{place.position.x - x, place.position.y - y, place.position.z - ahead.z * kBehind};
        const V3 way = physics::pointBack(body->frame.pose, end);
        body->push({{0, physics::SoftForm::Straight}, std::vector<V3>(4, way)}, body->spring.way / (world.space->softBodies().time.rate - body->spring.speed));
    }
    void shoot() {  // 0x8bd90
        if (!arrow_.get() || !dummy_.get()) return;
        dummy_->standAside(true);
        dummy_->hidden = true;
        const V3 lies = dummy_->root().place().position;
        const Aim aim = aims();
        V3 way;
        if (aim.sure) {
            const double level = physics::cosine(static_cast<double>(aim.tilt));
            way = physics::rotate(pack()->root().place().turn,
                                  {physics::cosine(static_cast<double>(aim.turn)) * level, physics::sine(static_cast<double>(aim.turn)) * level, physics::sine(static_cast<double>(aim.tilt))});
        } else {
            way = physics::axisX(dummy_->root().place().turn);
        }
        const V3 at = physics::softPoint(*dummy_->root().body, {}), moves = dummy_->root().speed().linear, own = way * static_cast<double>(later() ? aim.speed : launchSpeed);
        const V3 speed{own.x + moves.x, own.y + moves.y, own.z + moves.z};
        const double seconds = world.stepLength();
        const f32 z = speed.z * seconds;
        Pack& arrow = *arrow_;
        arrow.setPlace({{speed.x * seconds + at.x, speed.y * seconds + at.y, z + at.z}, physics::along(way)});
        arrow.setSpeed({speed, {}});
        if (later()) arrow.activateNow();  // PS2 0x195160: it flies in this step already
        else arrow.activate();
        world.space->ignore(*arrow.body, *pack()->rootPack()->body, 0.25);
        if (auto* harpoon = dynamic_cast<funcs::Harpoon*>(arrow.find("dp_harpoon", false))) {
            harpoon->by = car_;
            if (Func* commentary = pack()->find("dwKillCommentary", false)) harpoon->weapon = commentary;
        }
        // Only the computer runs out of them
        if (car_.get() && car_->active && !car_->player && --uses_ < 1) leaves_ = true;
        loaded_ = false, reload_ = {};
        hear(data().launch, lies);
    }

    // ---- Who sits there
    Aim aims() const {  // 0x8bb80: at whom the computer would shoot from there, and a player's arrow goes by itself
        // PS2 0x25e7b0, HD 0x29af8: with nobody there it looks a little up
        const Aim nobody{0, later() ? 0.125f : 0.0f, false, launchSpeed};
        const funcs::Planner* driver = car_.get() ? funcs::plannerOf(*car_) : nullptr;
        if (!driver) return nobody;
        const physics::Pose place = worldPlace();
        const Pack* best = nullptr;
        f32 least = std::numeric_limits<float>::max();
        for (const Ref<Pack>& one : driver->possible) {
            if (one->kind() == 0xb) continue;
            const V3 at = physics::pointBack(place, one->root().place().position);
            if (later() && at.x <= 1) continue;
            const double x = at.x, score = (x - std::abs(x) * 0.75) * x + at.z * at.z + at.y * at.y;
            if (score < least) least = score, best = one.get();
        }
        if (!best) return nobody;
        Aim out;
        V3 way;
        if (later()) {
            way = funcs::throwAt(*pack()->rootPack(), place.position, {}, *best, best->root().speed().linear, launchSpeed);
            out.speed = static_cast<float>(std::sqrt(dot(way, way)));
            physics::normalize(way);
        } else {
            const funcs::Weapon* weapon = nullptr;
            for (const Ref<Func>& func : pack()->funcs)
                if ((weapon = dynamic_cast<const funcs::Weapon*>(func.get()))) break;
            if (!weapon) return nobody;
            way = weapon->aim(*best, launchSpeed);
        }
        const V3 own = physics::rotateBack(pack()->root().place().turn, way), to = best->root().place().position;
        const double dx = to.x - place.position.x, dy = to.y - place.position.y, dz = to.z - place.position.z;
        const V3 ahead = physics::axisX(place.turn);
        out.sure = dz * dz + dy * dy + dx * dx <= 9216.0 && ahead.z * way.z + ahead.y * way.y + way.x * ahead.x > static_cast<double>(0.925f);
        out.turn = physics::arcTangent(static_cast<double>(own.y), static_cast<double>(own.x));
        out.tilt = physics::arcTangent(static_cast<double>(own.z), std::sqrt(own.x * own.x + own.y * own.y));
        return out;
    }

    void steer(Pack& car) {  // 0x8c110
        const funcs::Wishes wishes = funcs::wishesOf(car);
        const float turnWas = turn_, tiltWas = tilt_;
        const double seconds = world.stepLength(), turn = turn_, tilt = tilt_;
        if (wishes.computer) {
            const Aim aim = aims();
            const double by = (aim.turn - turn) * seconds;
            turn_ = static_cast<float>((later() ? by * 0.5 : by + by) + turn);  // PS2 0x25dcd0, HD 0x2b050
            tilt_ = static_cast<float>((-static_cast<double>(aim.tilt) - tilt) * seconds + tilt);
            if (aim.sure) shoots_ = true;
        } else {
            const double by = -static_cast<double>(wishes.turn) * seconds;
            shoots_ = wishes.triggers[1], leaves_ = wishes.triggers[0];
            turn_ = static_cast<float>((later() ? by : by + by) + turn);
            tilt_ = static_cast<float>(-static_cast<double>(wishes.pitch) * seconds * (later() ? 0.5 : 1.0) + tilt);
        }
        const auto keep = [](float& way, const V3& within) {
            if (within.x > way) way = within.x.value();
            else if (way > within.y) way = within.y.value();
        };
        keep(tilt_, tiltLimit), keep(turn_, turnLimit);
        const auto creaks = [&](bool moves, float& next, uint8_t signal, const Ref<Object>& sound) {
            if (!moves || !(world.time() > next)) return;
            const physics::Frame* part = search(*pack()->rootPack()->root().body, [signal](const physics::FrameData& f) { return f.signal == signal; });  // 0x8bb30
            if (!part || !(std::abs(static_cast<double>(physics::jointOf(*part).speeds()[0])) <= static_cast<double>(0.05f))) return;
            hear(sound, worldPoint());
            next = static_cast<float>(static_cast<double>(world.time()) + 0.5);
        };
        creaks(turnWas != turn_, nextTurnSound_, 1, data().turns);
        creaks(tiltWas != tilt_, nextTiltSound_, 3, data().tilts);
    }

    void act() {
        switch (state_) {
            case State::Broken: break;
            case State::Free:
                if (!time_.start(world, 2)) break;
                car_ = {};
                openStage();
                uses_ = data().uses;
                break;
            case State::Lifts:
                time_.start(world, 0.5);
                hold();
                if (time_.over(world)) go(State::Settles), shutStage();
                break;
            case State::Settles:
                time_.start(world, 0.5);
                hold();
                if (time_.over(world)) go(State::Shoots);
                break;
            case State::Shoots: {
                const auto later = [&] { return static_cast<float>(static_cast<double>(world.time()) + 10.0); };
                if (time_.start(world, static_cast<double>(0.1f))) until_ = later();
                hold();
                if (leaves_ || until_ < world.time()) go(State::Ends);
                else if (shoots_ && loaded_) shoot(), until_ = later();
                break;
            }
            case State::Ends:
                time_.start(world, static_cast<double>(0.1f));
                hold();
                if (time_.over(world)) go(State::Flips), openStage();
                break;
            case State::Flips:
                if (time_.start(world, 1)) {
                    flip();
                    if (car_.get() && car_->active) throwOff(*car_), car_->setDamage(0);
                }
                if (time_.over(world)) car_ = {}, go(State::Free);
                break;
            case State::Rests:
                time_.start(world, 1);
                if (time_.over(world)) car_ = {}, go(State::Free);
                break;
        }
    }

    void takeOver(Pack& car, double seconds, uint8_t flags) const {
        if (funcs::Car* its = funcs::carOf(car)) its->takeOver(seconds, 2, flags);
    }

    void hold() const {  // 0x8b770
        using Control = physics::CarControl;
        Pack* car = car_.get();
        if (!car || !car->active) return;
        const Shared& s = data();
        physics::Frame& root = *car->root().body;
        if (Camera* camera = later() ? nullptr : world.cameraOf(car)) {  // PS2 0x25e000 asks for it and leaves it alone
            // Behind and above where it will be in four steps
            const f32 ahead = static_cast<double>(world.stepLength()) * 4.0;
            const auto on = [](const V3& way, double times, const V3& from) {
                const f32 z = way.z * times;
                return V3{way.x * times + from.x, way.y * times + from.y, z + from.z};
            };
            physics::Pose place = car->root().place();
            place.position = on(root.speed.linear, ahead, place.position);
            physics::turnBy(place.turn, root.speed.angular * static_cast<double>(ahead));
            const V3 x = physics::axisX(place.turn), look = on(x, s.cameraBehind, place.position);
            camera->goTo(on(physics::axisZ(place.turn), s.cameraAbove, on(x, -s.cameraBehind, place.position)), &look, false, 2);
        }
        takeOver(*car, 0.125, Control::kStiff | Control::kDisableDriving | (later() ? Control::kHolds : 0));
        const physics::Pose own = worldPlace();
        const physics::Frame& base = *base_->body;
        const V3 up = physics::axisZ(own.turn);
        const f32 y = up.y * height_, z = up.z * height_;
        const V3 at{up.x * height_ + base.pose.position.x, y + base.pose.position.y, z + base.pose.position.z};
        const V3 turn = physics::springPull(physics::axisAngle(physics::turnOver(root.pose.turn, own.turn)), root.speed.angular - base.speed.angular, 16, 1);
        const V3 push = physics::springPull(at - root.pose.position, root.speed.linear - physics::speedAt(base, at), 16, 1);
        physics::pushInWorld(root, {push, turn}, 4);
    }

    void flip() {  // 0x8b6f0
        Pack& top = *pack()->rootPack();
        top.setSignal(4, 1.5f);
        if (car_.get() && car_->active) world.space->ignore(*top.body, *car_->body, 2);
        hear(data().flip, top.root().place().position);
    }
    void throwOff(Pack& car) const {  // 0x8b2a0: to a place beside the ballista, and round itself once
        using Control = physics::CarControl;
        const physics::Pose from = car.root().place();
        const V3 way = physics::axisX(from.turn) * static_cast<double>(flipsTo), top = pack()->rootPack()->root().place().position;
        const f32 ty = way.y + top.y, tz = way.z + top.z + 5.0;
        const double x = way.x + top.x - from.position.x, y = ty - from.position.y, z = tz - from.position.z;
        const f32 seconds = std::sqrt(y * y + x * x) / flipSpeed;
        const double each = 1.0 / seconds, times = -f32(each);
        const f32 up = each * z - world.gravity().z * seconds * 0.5;
        V3 to{x, y, 0};
        physics::normalize(to);
        const physics::Motion speed{{to.x * flipSpeed, to.y * flipSpeed, up}, {0.0 * times, times * kTurn, 0.0 * times}};
        physics::jointOf(*car.root().body).steer(&speed.linear.x, 5);
        takeOver(car, seconds, Control::kStiff | Control::kDisableDriving | Control::kDisableFlightStabilizer | Control::kEndsOnGround);
    }

    bool ready_ = false, loaded_ = false;       // +38, +3a
    bool shoots_ = false, leaves_ = false;      // +3b, +3c
    float turn_ = 0, tilt_ = 0;                 // +40, +44
    f32 height_;                                // +48: of the car over the ground that it stands on
    float until_ = 0;                           // +4c
    int32_t uses_ = 0;                          // +50
    float nextTurnSound_ = 0, nextTiltSound_ = 0;  // +54, +58
    State state_ = State::Free;                 // +5c
    Timer time_, reload_;                       // +60, +70
    Weak<Pack> dummy_;                          // +80
    Ref<Pack> arrow_, car_;                     // +84, +88
    Weak<Func> screen_;                         // +8c: the smoosh_handler
    Weak<Frame> base_, string_;                 // +90, +94
};

}  // namespace
RERUN_FUNC(dp_ballista_base, Shared, Ballista);
}  // namespace rerun::world
