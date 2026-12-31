// Something that hangs from one end and swings: flags, Skully's and Dominique's hair, a fuse (0x5df50). The far end of the frame's soft body
// is a point on a spring, driven by how the frame speeds up, by drag and by weight; half way there a second point follows it.
// The later versions (PAL 0x299210) hold it by its angle and let it beat with the music: under Overdrive, and the team flags always (pita/overdrive.cpp).
#include <cmath>

#include "funcs/match_parts.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

enum Root : int32_t { Stiff = 0, Hinge = 1, Turns = 2, Upright = 3 };  // how its near end goes with it

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float spring = 0, drag = 0, damping = 0, straighten = 0;  // +34, +38, +3c, +40
    float weight = 0, inertia = 0;                            // +44, +48
    physics::V3 least, most;                                  // +4c, +58
    float secondFrequency = 0, secondDamping = 0;             // +64, +68
    int32_t root = Stiff;                                     // +6c
    bool later = false;
    float turnDamping = 0, turnHold = 0;  // PAL +3c, +40: how much of the drag across goes by itself; how far it is held to its rest, 0 to 1
    void load(Fields& f) override {
        f("WarpSpringKs", spring), f("WarpDrag", drag);
        later = f.has("WarpAngK");
        if (later) f("WarpAngD", turnDamping), f("WarpAngK", turnHold);
        else f("WarpKd", damping), f("WarpKsAng", straighten);
        f("warpGravityScale", weight), f("accScale", inertia);
        f("rangeMin", least), f("rangeMax", most);
        f("secondFreq", secondFrequency), f("secondDamp", secondDamping);
        f("rootDof", root);
    }
};

class FlagActuator final : public Func, public Cloth {
public:
    using Func::Func;

    void runs(bool on) override {  // 0x5de10
        if (!on) return;
        const f32 length = halfOf() * 2.0;
        end_ = {length, 0, 0};
        middle_ = {length * 0.5, 0, 0};
        endSpeed_ = middleSpeed_ = {};
    }

    void setSize(float size) override { size_ = size; }

    void step() override {
        const Pack& all = *frame->pack->rootPack();
        if (all.damage == 4) return;
        physics::SoftBody& body = world.space->softBodies().force(*frame->body);
        if (body.keeps) return;
        const bool ours = body.priority <= 7;
        if (frame->body->priority >= 7) {
            if (!ours) return;
            body.priority = 7;
            body.setSpring(2, 1);
            return;
        }
        const uint8_t kind = body.form().kind;
        if (kind != physics::SoftForm::Curved && kind != physics::SoftForm::Straight) return;
        if (ours) body.priority = 7, body.spring = {0, 0};  // 0x1a7770 with 0 and 0
        const f32 length = halfOf() * 2.0;
        const bool later = data().later;
        V3 way = later ? heldWay(length) : end_;
        normalize(way);
        f32 beat = 0;
        if (later) beat = moveLaterEnd(length, way);
        else moveEnd(length, way);
        const std::vector<V3>& rest = body.shape->rest.at;
        std::vector<V3> to = body.points().at;
        if (kind == physics::SoftForm::Curved) {
            if (later) moveLaterMiddle(length, way, beat);
            else moveMiddle(length, way);
            curved(length, rest, to);
        } else {
            straight(rest, to);
        }
        body.overwrite(std::move(to));
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(speedBefore_), h.add(end_), h.add(middle_), h.add(endSpeed_), h.add(middleSpeed_), h.add(size_);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    f32 halfOf() const { return world.space->softBodies().shape(*frame->body)->half.x; }  // l1_frame +9c

    static void keepIn(f32& place, f32& speed, double least, double most) {
        if (most < place) {
            place = most;
            if (speed > 0.0) speed = speed * -0.25;
        }
        if (least > place) {
            place = least;
            if (speed < 0.0) speed = speed * -0.25;
        }
    }

    struct Pushed {
        V3 faster, speed;  // in the frame
    };
    Pushed pushed(double most) {
        const double rate = static_cast<double>(physics::kStepRate);
        const physics::Q4& turn = frame->place().turn;
        const physics::Motion now{softSpeed(*frame->body, {}), frame->speed().angular};
        // That of its turning is worked out too, but nothing uses it
        V3 faster = rotateBack(turn, {(now.linear.x - speedBefore_.linear.x) * rate, (now.linear.y - speedBefore_.linear.y) * rate,
                                      f32(now.linear.z - speedBefore_.linear.z) * rate});
        limitLength(faster, most);
        const V3 speed = rotateBack(turn, now.linear);
        speedBefore_ = now;
        return {faster, speed};
    }

    void keepEnd(f32 length) {
        const Shared& s = data();
        keepIn(end_.x, endSpeed_.x, length + s.least.x, length + s.most.x);
        keepIn(end_.y, endSpeed_.y, s.least.y, s.most.y);
        keepIn(end_.z, endSpeed_.z, s.least.z, s.most.z);
    }

    void moveEnd(f32 length, const V3& way) {
        const Shared& s = data();
        const double dt = static_cast<double>(physics::kStepSeconds);
        const physics::Q4& turn = frame->place().turn;
        const auto [faster, speed] = pushed(64);
        const double drag = -static_cast<double>(s.drag), weight = static_cast<double>(s.weight), inertia = static_cast<double>(s.inertia);
        const V3 dragged = speed * drag, down = rotateBack(turn, world.gravity());
        const double back = static_cast<double>(s.straighten);
        V3 force(down.x * weight - faster.x * inertia, down.y * weight - f32(faster.y * inertia), 0);
        const double z = f32(down.z * weight) - f32(faster.z * inertia);
        if (s.root == Hinge) {
            force.z = z - back * end_.z;
        } else {
            force.x = f32((length - end_.x) * back) + force.x;
            force.y = -end_.y * back + force.y;
            force.z = -end_.z * back + z;
        }
        const physics::SpringGains gains = physics::springOf({s.spring, s.damping}, {physics::kStepSeconds, physics::kStepRate});
        endSpeed_ = {force.x * dt + endSpeed_.x, force.y * dt + endSpeed_.y, f32(force.z * dt) + endSpeed_.z};

        const V3 v = endSpeed_, e = end_;
        const f32 ax = f32(gains.speed * (dragged.x - v.x)) + f32(f32(way.x * length - e.x) * gains.way);
        const double ay = gains.speed * (dragged.y - v.y) + f32(gains.way * (way.y * length - e.y));
        const f32 az = f32(gains.speed * f32(dragged.z - v.z)) + gains.way * (f32(way.z * length) - e.z);
        const f32 vx = f32(ax * dt) + v.x;
        const double vy = ay * dt + v.y, vz = f32(az * dt) + v.z;
        endSpeed_ = {vx, vy, vz};
        end_ = {f32(vx * dt) + e.x, f32(vy * dt) + e.y, vz * dt + e.z};
        keepEnd(length);
    }

    V3 heldWay(f32 length) const {
        const Shared& s = data();
        const double hold = static_cast<double>(s.turnHold);
        if (s.root == Hinge) return {end_.x, end_.y, end_.z - end_.z * hold};
        return {(length - end_.x) * hold + end_.x, end_.y - end_.y * hold, end_.z - end_.z * hold};
    }

    f32 moveLaterEnd(f32 length, const V3& way) {  // returns how the music pushes it up
        const Shared& s = data();
        const double dt = static_cast<double>(physics::kStepSeconds);
        const auto [faster, speed] = pushed(128);
        const double drag = static_cast<double>(s.drag), weight = static_cast<double>(s.weight), inertia = static_cast<double>(s.inertia);
        const V3 down = rotateBack(frame->place().turn, world.gravity());
        f32 beat = 0;
        if (physics::dot(speed, speed) > 16.0) {
            beat = length * 4.0 * (inertia + drag) * static_cast<double>(world.beat.strength());
            if (world.beat.pulse()) beat = beat * -2.0;
        }
        const V3 force(down.x * weight - faster.x * inertia, down.y * weight - faster.y * inertia + beat, down.z * weight - faster.z * inertia);
        const physics::SpringGains gains = physics::springOf({s.spring, 0}, {physics::kStepSeconds, physics::kStepRate});
        endSpeed_ = {force.x * dt + endSpeed_.x, force.y * dt + endSpeed_.y, force.z * dt + endSpeed_.z};
        const V3 d(-drag * speed.x - endSpeed_.x, -drag * speed.y - endSpeed_.y, -drag * speed.z - endSpeed_.z);
        const double across = static_cast<double>(s.turnDamping);
        const f32 along = physics::dot(d, way) * (1.0 - across);
        const V3 a((way.x * length - end_.x) * gains.way + (d.x * across + way.x * along) * gains.speed,
                   (way.y * length - end_.y) * gains.way + (d.y * across + way.y * along) * gains.speed,
                   (way.z * length - end_.z) * gains.way + (d.z * across + way.z * along) * gains.speed);
        endSpeed_ = {a.x * dt + endSpeed_.x, a.y * dt + endSpeed_.y, a.z * dt + endSpeed_.z};
        end_ = {endSpeed_.x * dt + end_.x, endSpeed_.y * dt + end_.y, endSpeed_.z * dt + end_.z};
        keepEnd(length);
        return beat;
    }

    void moveLaterMiddle(f32 length, const V3& way, f32 beat) {
        const Shared& s = data();
        const double dt = static_cast<double>(physics::kStepSeconds);
        const V3 half = end_ * 0.5;
        V3 to(half.x, half.y, half.z * 0.5);
        if (s.root != Hinge) {
            to = {half.x * 0.375 + length * 0.3125, half.y * 0.375, half.z * 0.375};
            const f32 out = physics::dot(middle_ - half, way) * 0.5, fast = physics::dot(middleSpeed_, way) * 0.5;
            middle_ = middle_ - way * out, middleSpeed_ = middleSpeed_ - way * fast;
        }
        // The program adds the end's speed here; the Xbox takes it away
        const V3 a = physics::springPull(to - middle_, middleSpeed_ + endSpeed_ * 0.5, static_cast<double>(s.secondFrequency), static_cast<double>(s.secondDamping));
        middleSpeed_ = {a.x * dt + middleSpeed_.x, (a.y - beat) * dt + middleSpeed_.y, a.z * dt + middleSpeed_.z};
        middle_ = {middleSpeed_.x * dt + middle_.x, middleSpeed_.y * dt + middle_.y, middleSpeed_.z * dt + middle_.z};
    }

    void moveMiddle(f32 length, const V3& way) {
        const Shared& s = data();
        const double dt = static_cast<double>(physics::kStepSeconds);
        double x, vx;
        f32 y, z, vy, vz;
        if (s.root == Hinge) {
            x = end_.x * 0.5, y = end_.y * 0.5, z = end_.z * 0.5;
            vx = endSpeed_.x * 0.5, vy = endSpeed_.y * 0.5, vz = endSpeed_.z * 0.5;
        } else {
            constexpr double kEnd = static_cast<double>(0.3375f), kRoot = static_cast<double>(0.1625f);
            x = length * kRoot + end_.x * kEnd, y = end_.y * kEnd, z = end_.z * kEnd;
            vx = endSpeed_.x * kEnd, vy = endSpeed_.y * kEnd, vz = endSpeed_.z * kEnd;
            // Half of what it is out of the middle along the way goes away
            const double dx = f32(middle_.x - end_.x * 0.5), dy = middle_.y - end_.y * 0.5, dz = middle_.z - f32(end_.z * 0.5);
            const f32 out = (dx * way.x + dy * way.y + dz * way.z) * 0.5;
            middle_ = {middle_.x - way.x * out, middle_.y - out * way.y, middle_.z - f32(out * way.z)};
            const double fast = (middleSpeed_.y * way.y + middleSpeed_.z * way.z + way.x * middleSpeed_.x) * 0.5;
            middleSpeed_ = {middleSpeed_.x - way.x * fast, middleSpeed_.y - f32(fast * way.y), middleSpeed_.z - f32(fast * way.z)};
        }
        const V3 faster(middleSpeed_.x - vx, middleSpeed_.y - vy, middleSpeed_.z - vz), off(x - middle_.x, y - middle_.y, z - middle_.z);
        const V3 a = physics::springPull(off, faster, static_cast<double>(s.secondFrequency), static_cast<double>(s.secondDamping));
        middleSpeed_ = {a.x * dt + middleSpeed_.x, a.y * dt + middleSpeed_.y, f32(a.z * dt) + middleSpeed_.z};
        middle_ = {dt * middleSpeed_.x + middle_.x, dt * middleSpeed_.y + middle_.y, f32(dt * middleSpeed_.z) + middle_.z};
    }

    // Points of one end, at rest about `about`: turned so and put about `at`
    void turned(const std::vector<V3>& rest, std::vector<V3>& to, size_t first, size_t count, const V3& about, const physics::Axes& axes, const V3& at) const {
        for (size_t i = first; i < first + count; i++) to[i] = sized(at, fromAxes(axes, rest[i] - about));
    }
    V3 sized(const V3& a, const V3& b) const { return {(a.x + b.x) * size_, f32(a.y + b.y) * size_, f32(a.z + b.z) * size_}; }
    static physics::Axes axesAlong(const V3& way, bool upright) {
        physics::Axes axes{};
        axes[0] = way;
        axes[2] = {0, 0, 1};
        straighten(axes, upright ? 2 : 0, upright ? 0 : 2);
        return axes;
    }
    bool upright() const { return data().root == Hinge || data().root == Upright; }

    static V3 between(const V3& a, const V3& b) { return {(a.x + b.x) * 0.5, (a.y + b.y) * 0.5, f32(a.z + b.z) * 0.5}; }
    static V3 between(const V3& a, const V3& b, const V3& c) {  // c counts for two
        return {f32((a.x + b.x) * 0.25) + c.x * 0.5, (a.y + b.y) * 0.25 + c.y * 0.5, f32(f32(a.z + b.z) * 0.25) + f32(c.z * 0.5)};
    }

    void straight(const std::vector<V3>& rest, std::vector<V3>& to) const {
        const V3 near = between(rest[0], rest[1]);
        if (data().root != Stiff) turned(rest, to, 0, 2, near, axesAlong(end_, upright()), near);
        turned(rest, to, 2, 2, between(rest[2], rest[3]), axesAlong(end_, false), near + end_);
    }

    void curved(f32 length, const std::vector<V3>& rest, std::vector<V3>& to) const {
        const V3 near = between(rest[0], rest[1], rest[2]);
        V3 middle = middle_, end = end_;
        // As long as at rest, from its root over the middle to the end
        const double x = end.x - middle.x, y = end.y - middle.y;
        const f32 z = end.z - middle.z;
        const double all = std::sqrt(x * x + y * y + z * z) + std::sqrt(middle.x * middle.x + middle.y * middle.y + middle.z * middle.z);
        if (all > 0.0) {
            const double by = length / all;
            middle = middle * by, end = end * by;
        }
        if (data().root != Stiff) turned(rest, to, 0, 3, near, axesAlong(middle, upright()), near);
        to[3] = sized(near, middle);
        turned(rest, to, 4, 3, between(rest[4], rest[5], rest[6]), axesAlong(end - middle, data().root == Hinge), end + near);
    }

    physics::Motion speedBefore_;    // +14
    V3 end_, middle_;                // +2c, +38: from its root, in the frame
    V3 endSpeed_, middleSpeed_;      // +44, +50
    f32 size_ = 1;                   // +5c: dp_flagAnimator changes it
};

}  // namespace

RERUN_FUNC(dwFlagActuator, Shared, FlagActuator);

}  // namespace rerun::world
