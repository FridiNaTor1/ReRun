// A cave with something in it: eyes that blink in the dark. A car that comes in is drawn to its middle, and after a moment its pieces fly out one
// after the other, until nothing is left of it
#include <algorithm>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/kill_commentary.h"
#include "funcs/match_parts.h"
#include "funcs/points.h"
#include "funcs/weapon.h"
#include "funcs/wound.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = 0;                    // +34
    float pull = 0;                        // +38: seconds, as all these
    float before = 0, eats = 0, after = 0, rests = 0;  // +3c to +48
    int32_t eyes = 0;                      // +4c: the group of their targets
    float blinks = 0;                      // +50: in a second
    float blink = 0, blinkSpread = 0;      // +54, +58
    V3 pieceAt, pieceSpeed, pieceTurning;  // +5c, +68, +74
    V3 pieceAtSpread;                      // +80: used for nothing
    V3 speedSpread, turningSpread;         // +8c, +98
    V3 camera;                             // +a4
    std::array<Ref<Object>, 3> sounds;     // +b0, +b8, +c0
    MessageList begins, ends;              // +c8, +d0: eating
    int32_t score = 0;                     // +d8
    std::array<Scalar, 2> rumble{};        // +dc
    void load(Fields& f) override {
        f("m1_sensorId", sensor), f("m1_pullTime", pull), f("m1_preRendWaitTime", before), f("m1_rendTime", eats), f("m1_postRendWaitTime", after);
        f("m1_resetTime", rests), f("m1_eyeTargetGroup", eyes), f("m1_blinkFrequency", blinks), f("m1_blinkLength", blink);
        f("m1_blinkLengthOffset", blinkSpread), f("m1_launchPartLc", pieceAt), f("m1_launchPartLinSpeed", pieceSpeed);
        f("m1_launchPartAngSpeed", pieceTurning), f("m1_launchPartLcOffset", pieceAtSpread), f("m1_launchPartLinSpeedOffset", speedSpread);
        f("m1_launchPartAngSpeedOffset", turningSpread), f("m1_cameraLc", camera), f("m1_rendSoundA", sounds[0]), f("m1_rendSoundB", sounds[1]);
        f("m1_rendSoundC", sounds[2]), f("m1_startRendMsgs", begins), f("m1_endRendMsgs", ends), f("m1_killScoreId", score);
        f("m1_rendRumble", rumble);
    }
};

struct CritterDen final : Func {
    using Func::Func;
    Shared& data() const { return static_cast<Shared&>(*shared); }

    void loaded() override { funcs::setKillLines(*pack(), {0xc0, 0xc1, 0xc2, 0xc3}); }
    void packActive(bool active) override {  // 0xca090
        if (active) world.after(0, {&start, this, 0});
        else forget();
    }
    void drop() override { forget(), Func::drop(); }

    physics::Answer contact(const physics::Contact& c) override {  // 0xc9b50
        if (!ready_) return physics::Answer::Go;
        if (world.setup.rules.overdrive()) {  // PS2 0x30ad30: it eats walkers and shelves, too
            if (!funcs::sensorHears(data().sensor, c)) return physics::Answer::Go;
            Pack& other = *c.other->pack->owner;
            if (other.kind() == 6 || other.kind() == 8 || other.kind() == 10) take(other);
            return physics::Answer::Ignore;
        }
        if (funcs::sensorHears(data().sensor, c) && c.other->pack->owner->kind() == 6) take(*c.other->pack->owner);
        return physics::Answer::Ignore;
    }

    void step() override {  // 0xcaa60
        if (!ready_) return;
        const size_t held = held_.size();
        draw();
        for (size_t i = held; i-- > 0;)
            if (!hold(held_[i])) held_.erase(held_.begin() + static_cast<std::ptrdiff_t>(i));
        endBlinks();
        // Of the state as it was before this step changes it
        const f32 part = length_ < 0 ? 0.0 : length_ == 0 ? 1.0 : (static_cast<double>(world.time()) - since_) / length_;
        switch (state_) {
            case State::Waits:
                if (1.0 / data().blinks < static_cast<double>(world.time()) - lastBlink_) blink();
                if (!drawn_.empty()) wake();
                break;
            case State::Wakes:
                if (part >= 1.0 && drawn_.empty()) eat();
                break;
            case State::Eats:
                if (held_.empty()) go(State::Ends, data().after), world.send(data().ends, this, frame.get());  // 0xc87b0
                break;
            case State::Ends:
                if (!drawn_.empty()) wake();
                if (part >= 1.0) go(State::Rests, data().rests);  // 0xc85b0
                break;
            case State::Rests:
                if (funcs::whole(world, static_cast<double>(eyes_.size()) * part * part) > open_) anyEye(true);
                if (!drawn_.empty()) wake();
                if (part >= 1.0) go(State::Waits, -1);  // 0xc8590
                break;
        }
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(static_cast<uint8_t>(state_)), h.add(since_), h.add(length_), h.add(open_), h.add(lastBlink_), h.add(sound_);
        for (const Weak<Pack>& eye : eyes_) h.add(eye);
        for (const Drawn& d : drawn_) h.add(d.car), h.add(d.since), h.add(d.from);
        for (const Held& c : held_) h.add(c.car), h.add(c.since), h.add(c.thrown), h.add(static_cast<uint32_t>(c.pieces.size()));
        for (const Blink& b : blinks_) h.add(b.eye), h.add(b.since), h.add(b.length);
    }

private:
    enum class State : uint8_t { Waits = 1, Wakes, Eats, Ends, Rests };
    struct Drawn {
        Weak<Pack> car;
        float since = 0;
        V3 from;
    };
    struct Held {
        Weak<Pack> car;
        float since = 0;
        std::vector<std::string> pieces;  // empty: thrown already
        int32_t thrown = 0;
    };
    struct Blink {
        Weak<Pack> eye;
        float since = 0, length = 0;
    };

    static void start(World& world, Object* object, int) {  // 0xc89c0
        auto& self = *static_cast<CritterDen*>(object);
        if (self.packInactive) return;
        self.ready_ = true;
        self.lastBlink_ = world.time();
        self.eyes_.clear();
        for (Pack* eye : funcs::findTargets(world, self.data().eyes, -1)) self.eyes_.push_back(eye);
        self.open_ = static_cast<int32_t>(self.eyes_.size());
        self.go(State::Waits, -1);
        if (Func* jitterer = self.pack()->find("jh_CameraJitterer", false)) self.jitterer_ = jitterer;
        self.sound_ = 0;
    }
    void forget() {  // 0xc9f80
        ready_ = false;
        eyes_.clear(), drawn_.clear(), held_.clear(), blinks_.clear(), jitterer_ = {};
    }
    void go(State to, float length) { since_ = world.time(), state_ = to, length_ = length; }

    void wake() {  // 0xc94e0: all eyes go out
        go(State::Wakes, data().before);
        for (const Weak<Pack>& eye : eyes_)
            if (eye.get()) eye->hidden = true;
        open_ = 0;
        blinks_.clear();
    }
    void eat() {  // 0xc8760
        go(State::Eats, -1);
        if (const auto* sound = as<Resource>(data().sounds[sound_].get())) world.hear(*this, {&sound->data, worldPoint(), {}});  // 0xc8510
        sound_ = (sound_ + 1) % 3;
        world.send(data().begins, this, frame.get());
    }

    int anyEye(bool opens) {  // 0xc8d60; -1: none that is not so already
        const auto n = static_cast<int>(eyes_.size());
        const int first = std::max(std::min(funcs::whole(world, static_cast<double>(world.random.next()) * n * static_cast<double>(3.051851e-05f)), n - 1), 0);
        for (int i = 0; i < n; i++) {
            const int at = (i + first) % n;
            Pack* eye = eyes_[static_cast<size_t>(at)].get();
            if (!eye || eye->hidden != opens) continue;
            eye->hidden = !opens;
            open_++;  // also when it shuts
            return at;
        }
        return -1;
    }
    void blink() {  // 0xc9910
        const int eye = anyEye(false);
        if (eye < 0) return;
        const float length = static_cast<float>(funcs::aside(world.random) * data().blinkSpread + data().blink);
        blinks_.push_back({eyes_[static_cast<size_t>(eye)], world.time(), length});
        lastBlink_ = world.time();
    }
    void endBlinks() {  // 0xc9310
        for (size_t i = blinks_.size(); i-- > 0;) {
            if (blinks_[i].length > static_cast<double>(world.time()) - blinks_[i].since) continue;
            if (Pack* eye = blinks_[i].eye.get()) eye->hidden = false;
            blinks_.erase(blinks_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    void take(Pack& car) {  // 0xc9a10
        for (const Drawn& d : drawn_)
            if (d.car == &car) return;
        drawn_.push_back({&car, world.time(), car.root().place().position});
        car.standAside(true);
        if (world.setup.rules.overdrive()) return car.setDamage(2);  // PS2 0x309460
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(car)) its->takeOver(1e6, 2, Control::kStiff | Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        car.setDamage(4);
    }
    static void keepStill(Pack& car) {
        car.setSpeed({});
        const physics::Motion none{};
        physics::jointOf(*car.root().body).steer(&none.linear.x, 9);
    }
    void look(Camera& camera) const { camera.goTo(physics::point(worldPlace(), data().camera), nullptr, false, 2); }

    void draw() {  // 0xca480, its first half
        for (size_t i = drawn_.size(); i-- > 0;) {
            const Drawn d = drawn_[i];
            Pack* car = d.car.get();
            bool there = car && car->active;
            if (there) {
                const f32 part = (static_cast<double>(world.time()) - d.since) / data().pull, within = part >= 1.0 ? 1.0 : part <= 0 ? 0.0 : static_cast<double>(part);
                physics::Pose place = car->root().place();
                const V3 to = worldPoint();
                const f32 z = to.z - d.from.z, x = (to.x - d.from.x) * within, y = (to.y - d.from.y) * within;
                place.position = {x + d.from.x, y + d.from.y, z * within + d.from.z};
                car->setPlace(place, false);
                keepStill(*car);
                if (Camera* camera = world.cameraOf(car)) look(*camera);
                if (part >= 1.0) {  // 0xca3d0
                    Held held{car, world.time(), {}, 0};
                    auto* custom = world.setup.rules.overdrive() ? nullptr : dynamic_cast<funcs::CustomCar*>(car->find("dp_CustomCar", false));
                    if (custom) held.pieces = custom->pieceBatches();  // PS2 0x2652a0 throws none
                    car->hidden = true;
                    held_.push_back(std::move(held));
                    there = false;
                }
            }
            if (!there) drawn_.erase(drawn_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    bool hold(Held& held) {  // its other half; false: that was it
        Pack* car = held.car.get();
        if (!car || !car->active) return false;
        const Shared& s = data();
        keepStill(*car);
        if (state_ != State::Eats) {
            if (Camera* camera = world.cameraOf(car)) look(*camera);
            return true;
        }
        // The later dens chew a second long, whatever their data say: PS2 0x3099d0, HD 0x154450
        const f32 part = (static_cast<double>(world.time()) - std::max(since_, held.since)) / (world.setup.rules.overdrive() ? 1.0f : s.eats);
        if (funcs::whole(static_cast<double>(held.pieces.size()) * part * part) > held.thrown) throwPiece(held.pieces), held.thrown++;
        if (Camera* camera = world.cameraOf(car)) {
            if (!(world.ticks() & 7))
                if (auto* jitterer = dynamic_cast<Jitterer*>(jitterer_.get())) jitterer->jitter(*camera);
            look(*camera);
        }
        world.shakePad(car, world.number(s.rumble[0]), world.number(s.rumble[1]), world.stepLength(), 9);
        if (!(part >= 1.0)) return true;
        if (world.setup.rules.overdrive()) {  // PS2 0x3099d0. Spit it out, even if the hit will be fatal.
            const auto place = worldPlace();
            car->setDamage(0);
            car->standAside(false);
            car->hidden = false;
            const V3 way = physics::axisX(place.turn);
            const V3 speed = funcs::aside(world.random, {0, 0, 20}, {4, 4, 4}) + way * 32;
            car->setPlace(place);
            car->setSpeed({speed, physics::cross(speed, world.up()) * 0.25});
            world.space->ignore(*car->body, *pack()->body, 1);
            funcs::wound(*car, {1, 0, nullptr, pack()->find("dwKillCommentary", false)});
            return false;
        }
        car->setDamage(5, nullptr, pack()->find("dwKillCommentary", false), funcs::pointsFor(s.score));
        return false;
    }

    void throwPiece(std::vector<std::string>& pieces) {  // 0xc8b40
        const auto n = static_cast<int>(pieces.size());
        if (!n) return;
        // One that is thrown already may come up again, and then nothing flies: the original wants to take the next one, but looks for another empty text
        // (0x276eb8) than the one that it puts there (0x27f84c)
        std::string& piece = pieces[static_cast<size_t>(funcs::whole(static_cast<double>(world.random.next()) * (n - 1) * static_cast<double>(3.051851e-05f)))];
        const Shared& s = data();
        const physics::Pose place = worldPlace();
        const V3 speed = funcs::aside(world.random, V3(), s.speedSpread) + s.pieceSpeed;
        const V3 turning = funcs::aside(world.random, V3(), s.turningSpread) + s.pieceTurning;
        funcs::throwBatch(world, piece, {physics::point(place, s.pieceAt), place.turn}, {physics::rotate(place.turn, speed), physics::rotate(place.turn, turning)});
        piece.clear();
    }

    bool ready_ = false;               // +14
    Weak<Func> jitterer_;              // +18
    std::vector<Weak<Pack>> eyes_;     // +1c
    std::vector<Drawn> drawn_;         // +20
    std::vector<Held> held_;           // +24
    std::vector<Blink> blinks_;        // +28
    State state_ = State::Waits;       // +2c
    float since_ = 0, length_ = -1;    // +30, +34: below 0: as long as it takes
    int32_t open_ = 0;                 // +38
    float lastBlink_ = 0;              // +3c
    uint32_t sound_ = 0;               // +40: the next one
};

}  // namespace
RERUN_FUNC(jh_CritterDen, Shared, CritterDen);
}  // namespace rerun::world
