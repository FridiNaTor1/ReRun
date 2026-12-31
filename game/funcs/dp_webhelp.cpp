// A spider's web across a gap. A car that drives into its front is held, pulled back with the web and shot to a given place; one that comes from
// behind bounces off. The web itself is the first frame below the pack's root, and bends with all that
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/moves.h"
#include "funcs/pull.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

constexpr float kTurn = 6.2831855f;  // 0x27afac
constexpr physics::SoftForm kSheet{1, physics::SoftForm::Sheet};
constexpr std::array<size_t, 2> kMiddles{4, 9};  // of its ten points: those that stand for u = v = 0

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> shoots, bounces;  // +34, +3c
    void load(Fields& f) override { f("m1_soundHelp", shoots), f("m1_soundBounce", bounces); }
};

struct WebHelp final : Func {
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    float slowest = 0;     // +14
    float sticks = 0;      // +18: for a state 2 that nothing in the original ever sets
    float speed = 0;       // +1c
    float angle = 0;       // +20: read and used for nothing, it is always 45 degrees
    V3 target, direction;  // +24, +30
    float pulls = 0;       // +3c: seconds
    bool helps = false;    // +40: else a car that is faster than `slowest` goes through
    bool reflects = false;  // +41: only stops it
    void load(Fields& f) override {
        f("m0_speedThreshold", slowest), f("m0_stickTime", sticks), f("m0_airVelocity", speed), f("m0_launchAngle", angle), f("m0_targetGc", target);
        f("m0_targetDir", direction), f("m0_pullBackTime", pulls), f("m0_allowHelp", helps), f("m0_reflectMode", reflects);
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned)
            world.after(0, {[](World&, Object* object, int) {  // 0x84bb0
                                auto& self = *static_cast<WebHelp*>(object);
                                if (!std::exchange(self.ready_, true)) self.holds_ = false, self.ends_ = kNever, self.back_ = {};
                            }, this, 0});
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0x85af0
        using physics::Answer;
        if (c.otherShape->byte(0x0f) & 0x10 || !funcs::isSensor(1, c)) return Answer::Go;
        Pack& other = *c.other->pack->owner->rootPack();
        const bool car = other.active && other.kind() == 6;
        if (!helps && car && c.speed > slowest) {
            letThrough(other, 1);
            return Answer::Go;
        }
        const bool front = physics::pointBack(worldPlace(), c.middle).x >= 0;
        const CanFly* flies = other.notes.find<CanFly>();
        if (car) {
            if (holds_) return Answer::Go;
            if (!(flies && flies->on)) {
                if (!front) {
                    bounce(other, c.normal);
                    return Answer::Go;
                }
                if (!reflects) hold(other);
                return Answer::Stop;
            }
        }
        if (!holds_) hits_.push_back(other.root().speed().linear);
        return Answer::Go;
    }

    void step() override {  // 0x85940
        if (holds_) {
            const bool there = car_ && car_->active;
            if (!started_) {
                started_ = true;
                ends_ = static_cast<float>(static_cast<double>(world.time()) + pulls);
                if (there) loosen(*car_, pulls);
            }
            if (!done_ && ends_ < world.time()) done_ = true;
            if (!done_ && there) {
                pullBack(*car_);
                bend(*car_);
            } else {
                if (there) {
                    if (const auto* sound = as<Resource>(data().shoots.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
                    shoot(*car_);
                }
                car_ = {};
                holds_ = started_ = done_ = false, ends_ = kNever;
                hits_.push_back(physics::axisX(pack()->rootPack()->root().place().turn));
                return;
            }
        }
        if (!hits_.empty()) twang();
    }

    void drop() override { car_ = {}, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(next_), h.add(back_), h.add(car_), h.add(holds_), h.add(started_), h.add(done_), h.add(ends_);
        for (const V3& hit : hits_) h.add(hit);
    }

private:
    static constexpr float kNever = 1e6f;  // 0x49742400

    void letThrough(Pack& other, float seconds) { world.space->ignore(*pack()->rootPack()->body, *other.body, seconds); }
    static void loosen(Pack& car, double seconds) {  // 0x84a20
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(car)) its->takeOver(seconds, 2, Control::kDisableFlightStabilizer | Control::kEndsOnGround);
    }
    physics::SoftBody* web() const {  // 0x85110
        const auto& below = pack()->rootPack()->root().body->children;
        return below.empty() ? nullptr : &world.space->softBodies().force(*below.front());
    }

    void bounce(Pack& car, const V3& normal) {
        physics::Frame& root = *car.root().body;
        V3 away{-normal.x, -normal.y, 0};
        physics::normalize(away);
        const V3 v = root.speed.linear;
        const double along = away.y * v.y + away.z * v.z + away.x * v.x;
        const double more = along < -12.0 ? along * -2.0 : along > 12.0 ? 0 : 12.0 - along;
        const f32 y = away.y * more, z = away.z * more;
        V3 to{away.x * more + v.x, y + v.y, z + v.z};
        if (to.z < 0) to.z = 0;
        physics::limitLength(to, 50);
        const double times = static_cast<double>(physics::kStepRate) * physics::wholeBody(root).bundledMass;
        const f32 dy = to.y - v.y, dz = to.z - v.z;
        world.space->push(root, {{(to.x - v.x) * times, dy * times, dz * times}, {}});
        hits_.push_back(root.speed.linear);
    }

    void hold(Pack& car) {
        car_ = &car;
        back_ = worldPlace();
        const V3 ahead = physics::axisX(back_.turn);
        const f32 y = ahead.y * 5.0, z = ahead.z * 5.0;
        back_.position = {back_.position.x - ahead.x * 5.0, back_.position.y - y, back_.position.z - z};
        physics::turnAbout(back_.turn, 1, -0.5235988f);
        holds_ = true, started_ = done_ = false, ends_ = kNever;
        letThrough(car, pulls);
    }

    void pullBack(Pack& car) const {  // 0x84e70
        physics::Frame& root = *car.root().body;
        const V3 at = root.pose.position, v = root.speed.linear;
        const double x = back_.position.x - at.x, y = back_.position.y - at.y;
        const f32 z = back_.position.z - at.z, twice = x + x;
        const f32 dx = twice - v.x, dy = y + y - v.y;
        const f32 hx = dx * 0.5, hy = dy * 0.5, hz = (static_cast<double>(z) + z - v.z) * 0.5;
        const V3 turn = physics::axisAngle(physics::turnOver(root.pose.turn, back_.turn));
        const physics::Motion to{{hx + v.x, hy + v.y, hz + v.z}, turn * 10.0};
        physics::jointOf(root).steer(&to.linear.x, 5);
    }

    void bend(Pack& car) const {  // 0x85130: the web's middle is where the car's tail is
        physics::SoftBody* body = web();
        if (!body) return;
        funcs::spring(*body, {10000, 1});
        const physics::Pose place = car.root().place();
        const physics::Box box = funcs::boxAtRest(car);
        const V3 ahead = physics::axisX(place.turn), middle = physics::point(place, box.centre);
        const f32 z = box.half.x * ahead.z;
        const V3 tail = physics::pointBack(body->frame.pose, {middle.x - box.half.x * ahead.x, middle.y - box.half.x * ahead.y, middle.z - z});
        body->at(tail);  // the original asks for its place and does nothing with it, but from then on it is known
        push(*body, tail);
    }
    void push(physics::SoftBody& body, const V3& way) const {
        physics::SoftPoints by{kSheet, std::vector<V3>(kSheet.points())};
        for (const size_t i : kMiddles) by.at[i] = way;
        body.push(by, body.spring.way / (world.space->softBodies().time.rate - body.spring.speed));
    }

    void shoot(Pack& car) {  // 0x85300
        if (physics::SoftBody* body = web()) funcs::swing(*body, 0.5f, 0.5f);
        letThrough(car, 3);
        const f32 flat = speed * static_cast<double>(0.707f);
        const V3 from = worldPoint();
        const double x = target.x - from.x, y = target.y - from.y;
        const f32 seconds = std::sqrt(y * y + x * x) / flat;
        const double each = 1.0 / seconds;
        const f32 up = each * (target.z - from.z) - world.gravity().z * seconds * 0.5;
        V3 way{x, y, 0}, to = direction;
        physics::normalize(way), physics::normalize(to);
        physics::Frame& root = *car.root().body;
        const V3 turn = physics::axisAngle(physics::turnOver(root.pose.turn, physics::along(to)));
        const double far = std::sqrt(turn.x * turn.x + turn.y * turn.y + turn.z * turn.z), rounds = seconds > 1.0 ? 3 : 0;  // and so often round itself
        double times = f32(each);
        if (far > 0.015625) times = (1.0 - rounds / far * kTurn) * times;
        const physics::Motion speeds{{way.x * flat, way.y * flat, up}, turn * times};
        physics::jointOf(root).steer(&speeds.linear.x, 5);
        loosen(car, f32(seconds * 0.5));
    }

    void twang() {  // 0x855e0
        physics::SoftBody* body = web();
        if (!body) return;
        V3 all;
        for (const V3& hit : hits_) all = {all.x + hit.x, all.y + hit.y, all.z + hit.z};
        hits_.clear();
        if (world.time() > next_) {
            if (const auto* sound = as<Resource>(data().bounces.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
            next_ = static_cast<float>(static_cast<double>(world.time()) + 0.25);
        }
        funcs::swing(*body, 0.25f, 1);
        const f32 along = physics::rotateBack(body->frame.pose.turn, all).x, within = along >= 32.0 ? 32.0 : along <= -32.0 ? -32.0 : static_cast<double>(along);
        push(*body, physics::axisX(body->frame.body->rest.turn) * within);
    }

    bool ready_ = false;                                // +42
    float next_ = 0;                                    // +4c: sound of a bounce
    physics::Pose back_;                                // +50: where it pulls a car to
    Ref<Pack> car_;                                     // +6c
    bool holds_ = false;                                // +70 is 1
    bool started_ = false, done_ = false;               // +74, +75: its time
    float ends_ = kNever;                               // +78
    std::vector<V3> hits_;                              // +84: speeds of what ran into it since the last step
};

}  // namespace
RERUN_FUNC(dp_webhelp, Shared, WebHelp);
}  // namespace rerun::world
