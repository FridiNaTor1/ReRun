#include "physics/joints.h"

#include <cmath>

namespace rerun::physics {
namespace {

// Settings of the original (pita's console variables)
constexpr float kEndFrequency = 4.0f;  // joint_limit_frequency, 0x2b3250
constexpr float kEndDamping = 0.5f;    // joint_limit_damp_ratio, 0x2b3254
constexpr float kPerFrequency = 6.0f;  // 0x2c0048
// The later versions': HD 0x22a7f0 (hinge, slide), 0x22b948 (universal), 0x22b2d8 (ball), PS2 0x170830 on
constexpr float kLaterEndFrequency = 5, kLaterEndInset = 0.015625f, kLaterBallDamping = 0.75f;

double squared(const f32* v, int n) {
    double sum = 0;
    for (int i = n; i-- > 0;) sum += v[i] * v[i];
    return sum;
}

// PS2 0x1775e0, HD 0x230888. Only travel is shortened. A commanded
// acceleration (priority above zero) always moves the whole step.
constexpr double kLinearLimit = 1024, kAngularLimit = 576;

double travelTime(const StepTime& time, const Frame& frame, double accelerationSquared, double limit) {
    if (time.laterRules && !frame.priority && accelerationSquared >= limit * limit) return time.seconds / 32;
    return time.seconds;
}

using Six = std::array<f32, 6>;
void put(Six& to, const Motion& m) { to = {m.linear.x, m.linear.y, m.linear.z, m.angular.x, m.angular.y, m.angular.z}; }
Motion motion(const Six& s) { return {V3{s[0], s[1], s[2]}, V3{s[3], s[4], s[5]}}; }

// Where the later versions' solver takes a frame's axes from: its turn, as far on as it turns now (PS2 0x1786d0)
Q4 turnAhead(const Frame& frame, Q4 turn, const StepTime& time) {
    turnBy(turn, frame.speed.angular * static_cast<double>(time.seconds));
    return turn;
}
Motion turningAt(const V3& angular, const V3& arm) { return {cross(angular, arm), angular}; }
V3 twistAt(const Motion& force, const V3& arm) { return force.angular - cross(force.linear, arm); }

// Moves in the world (rt_dof_33)
class FreeJoint : public MovingJoint {
public:
    using MovingJoint::MovingJoint;

    int ways() const override { return 6; }
    void setSpeed(const Motion& m) override { put(speed_, m); }
    f32* speeds() override { return speed_.data(); }
    f32* accelerations() override { return acceleration_.data(); }

    bool push(const f32* own, uint8_t priority) override {
        if (!takeOver(priority)) return false;
        for (size_t i = 0; i < 6; i++) acceleration_[i] = own[i];
        wakeWhenHard();
        return true;
    }
    bool steer(const f32* own, uint8_t priority) override {
        if (!takeOver(priority)) return false;
        for (size_t i = 0; i < 6; i++) acceleration_[i] = f32(own[i] - speed_[i]) * kStepRate;
        wakeWhenHard();
        return true;
    }
    void beginStep(Host& host, const StepTime& time) override {
        MovingJoint::beginStep(host, time);
        if (frame_.priority) acceleration_ = {};
    }
    void takeFrameSpeed() override {
        put(speed_, frame_.speed);
        acceleration_ = {};
    }
    Motion acceleration() const override { return motion(acceleration_); }

    void remember(JointMemory& m) const override { keep(m, frame_.pack->place); }
    void recall(const JointMemory& m) override { back(frame_.pack->place, m); }
    void place(JointMemory& m, const StepTime& time, bool again) override {
        Pose& p = frame_.pack->place;
        if (!again) move(p, m, time);
        frame_.speed = motion(speed_);
        frame_.pose = p;
    }
    void residual(const JointMemory&, const Motion& force, f32* out) const override {
        const f32 damping = frame_.body->damping;
        Six against;
        put(against, force);
        for (size_t i = 0; i < 6; i++) out[i] = f32(speed_[i] * damping) - against[i];
    }

    Motion speedFrom(const JointWays&, const StepTime& time) const override {  // PS2 0x177e40
        Six v;
        for (size_t i = 0; i < 6; i++) v[i] = speed_[i] + f32(acceleration_[i] * time.seconds);
        return motion(v);
    }
    void leftOver(const JointWays&, const StepTime&, const Motion& force, f32* out) const override {  // PS2 0x1774c0: nothing damps it
        Six against;
        put(against, force);
        for (size_t i = 0; i < 6; i++) out[i] = -against[i];
    }

protected:
    void keep(JointMemory& m, const Pose& p) const {
        m = {p.position.x, p.position.y, p.position.z, p.turn.w, p.turn.x, p.turn.y, p.turn.z,
             speed_[0], speed_[1], speed_[2], speed_[3], speed_[4], speed_[5]};
    }
    void back(Pose& p, const JointMemory& m) {
        p = {V3{m[0], m[1], m[2]}, Q4{m[3], m[4], m[5], m[6]}};
        for (size_t i = 0; i < 6; i++) speed_[i] = m[7 + i];
    }
    void move(Pose& p, const JointMemory& m, const StepTime& time) {
        for (size_t i = 0; i < 6; i++) speed_[i] = m[7 + i] + f32(acceleration_[i] * time.seconds);
        double dt = time.seconds, turn = dt;
        if (time.laterRules && kind() == JointKind::Free) {
            dt = travelTime(time, frame_, squared(acceleration_.data(), 3), kLinearLimit);
            turn = travelTime(time, frame_, squared(acceleration_.data() + 3, 3), kAngularLimit);
        }
        p.position = {dt * speed_[0] + m[0], f32(dt * speed_[1]) + m[1], f32(dt * speed_[2]) + m[2]};
        p.turn = {m[3], m[4], m[5], m[6]};
        turnBy(p.turn, {turn * speed_[3], turn * speed_[4], turn * speed_[5]});
        // Both limits are applied after the pose. Equality counts only for translation.
        const auto cap = [](f32* v, bool angular) {
            const double size = squared(v, 3);
            if (angular ? size <= 1048576 : size < 1048576) return;
            const double factor = 896 / std::sqrt(size);
            for (int i = 0; i < 3; ++i) v[i] *= factor;
        };
        if (dt < time.seconds) cap(speed_.data(), false);
        if (turn < time.seconds) cap(speed_.data() + 3, true);
    }
    void wakeWhenHard() {
        if (squared(&acceleration_[0], 3) >= 0.25 || squared(&acceleration_[3], 3) >= 0.015625) wakeUp(frame_);
    }

    Six speed_{}, acceleration_{};
};

// Moves in the axes of its parent (rt_dof_33_kin)
class LedJoint final : public FreeJoint {
public:
    using FreeJoint::FreeJoint;

    void setWay(const Motion& way) override {
        way_.position = way.linear;
        way_.turn = turnFrom(way.angular);
    }
    void putAt(const Pose& pose) override { way_ = pose; }
    void springTo(const Pose& key, bool turn, bool place, float frequency, float damping, uint8_t priority) override {
        const Motion now = motion(speed_);
        Motion a;
        if (turn) a.angular = springPull(axisAngle(turnOver(way_.turn, key.turn)), now.angular, frequency, damping);
        if (place) a.linear = springPull(key.position - way_.position, now.linear, frequency, damping);
        Six own;
        put(own, a);
        push(own.data(), priority);
    }
    void setBetween(const Pose& from, float part, const Pose& to, uint8_t priority) override {
        if (!takeOver(priority)) return;
        way_ = {between(from.position, part, to.position), between(from.turn, part, to.turn)};
        speed_ = {};
        acceleration_ = {};
    }
    void remember(JointMemory& m) const override { keep(m, way_); }
    void recall(const JointMemory& m) override { back(way_, m); }
    void place(JointMemory& m, const StepTime& time, bool again) override {
        if (!again) move(way_, m, time);
        Pose& pose = frame_.pose;
        pose.position += rotate(pose.turn, way_.position);
        const Motion own = motion(speed_);
        frame_.speed.linear = rotate(pose.turn, own.linear);
        frame_.speed.angular = rotate(pose.turn, own.angular);
        pose.turn = multiply(pose.turn, way_.turn);
    }
    void measure(JointWays& ways, const StepTime& time) const override {  // PS2 0x177bb0
        const FrameData& body = *frame_.body;
        const Q4& own = body.fixedPlace ? body.rest.turn : frame_.pack->place.turn;
        ways.axes = axesOf(turnAhead(frame_, frame_.parent ? multiply(frame_.parent->pose.turn, own) : own, time));
    }
    Motion speedFrom(const JointWays& ways, const StepTime& time) const override {  // PS2 0x177d40
        const Motion own = FreeJoint::speedFrom(ways, time);
        return {fromAxes(ways.axes, own.linear), fromAxes(ways.axes, own.angular)};
    }
    void leftOver(const JointWays& ways, const StepTime&, const Motion& force, f32* out) const override {  // PS2 0x177510
        Six against;
        put(against, {intoAxes(ways.axes, force.linear), intoAxes(ways.axes, force.angular)});
        for (size_t i = 0; i < 6; i++) out[i] = -against[i];
    }

private:
    Pose way_;
};

// A point in the world (rt_dof_30)
class FreePointJoint final : public MovingJoint {
public:
    using MovingJoint::MovingJoint;

    int ways() const override { return 3; }
    void setSpeed(const Motion& m) override { speed_ = m.linear; }
    f32* speeds() override { return &speed_.x; }
    f32* accelerations() override { return &acceleration_.x; }
    bool push(const f32* own, uint8_t priority) override {
        if (!takeOver(priority)) return false;
        acceleration_ = {own[0], own[1], own[2]};
        if (squared(&acceleration_.x, 3) >= 0.25) wakeUp(frame_);
        return true;
    }
    bool steer(const f32* own, uint8_t priority) override {
        if (!takeOver(priority)) return false;
        acceleration_ = {(own[0] - speed_.x) * kStepRate, (own[1] - speed_.y) * kStepRate, (own[2] - speed_.z) * kStepRate};
        if (squared(&acceleration_.x, 3) >= 0.25) wakeUp(frame_);
        return true;
    }
    void takeFrameSpeed() override {
        speed_ = frame_.speed.linear;
        acceleration_ = {};
    }
    Motion acceleration() const override { return {acceleration_, {}}; }
    void remember(JointMemory& m) const override {
        const V3& p = frame_.pack->place.position;
        m = {p.x, p.y, p.z, speed_.x, speed_.y, speed_.z};
    }
    void recall(const JointMemory& m) override {
        frame_.pack->place.position = {m[0], m[1], m[2]};
        speed_ = {m[3], m[4], m[5]};
    }
    void place(JointMemory& m, const StepTime& time, bool) override {
        speed_ = {time.seconds * acceleration_.x + m[3], f32(time.seconds * acceleration_.y) + m[4], f32(time.seconds * acceleration_.z) + m[5]};
        frame_.speed = {speed_, {}};
        V3& p = frame_.pack->place.position;
        p = {time.seconds * speed_.x + m[0], f32(time.seconds * speed_.y) + m[1], f32(time.seconds * speed_.z) + m[2]};
        frame_.pose.position = p;
    }
    void residual(const JointMemory&, const Motion& force, f32* out) const override {
        const f32 damping = frame_.body->damping;
        out[0] = damping * speed_.x - force.linear.x;
        out[1] = speed_.y * damping - force.linear.y;
        out[2] = speed_.z * damping - force.linear.z;
    }
    Motion speedFrom(const JointWays&, const StepTime& time) const override {  // PS2 0x177cc0
        return {speed_ + acceleration_ * static_cast<double>(time.seconds), {}};
    }
    void leftOver(const JointWays&, const StepTime&, const Motion& force, f32* out) const override {  // PS2 0x177460
        const V3 left = frame_.speed.linear * static_cast<double>(frame_.body->damping) - force.linear;
        out[0] = left.x, out[1] = left.y, out[2] = left.z;
    }

private:
    V3 speed_, acceleration_;
};

// One way about or along z (rt_dof_1)
class SingleJoint : public MovingJoint {
public:
    using MovingJoint::MovingJoint;

    int ways() const override { return 1; }
    f32* speeds() override { return &speed_; }
    f32* accelerations() override { return &acceleration_; }
    const f32* angles() const override { return &way_; }
    bool push(const f32* own, uint8_t priority) override {
        if (!takeOver(priority)) return false;
        acceleration_ = own[0];
        if (later_ && priority == 9) return true;  // PS2 0x172860: an end wakes nobody
        if (squared(&acceleration_, 1) >= 0.015625 || squared(&speed_, 1) >= 0.0625) wakeUp(frame_);
        return true;
    }
    void beginStep(Host& host, const StepTime& time) override {
        MovingJoint::beginStep(host, time);
        later_ = time.laterRules;
        if (frame_.priority) acceleration_ = 0;
        const FrameData& body = *frame_.body;
        const auto& ends = body.ends[2];
        if (body.flags & FrameData::kNoEnds) {
            wrapAngle(way_);
        } else if (time.laterRules) {
            const bool above = way_ > ends[1];
            if (frame_.active && !frame_.endless && (above || way_ < ends[0])) {
                const SpringGains g = springGains(kLaterEndFrequency, 1, time);
                const f32 end = above ? ends[1] : ends[0];
                f32 a = g.way * ((above ? end - kLaterEndInset : end + kLaterEndInset) - way_) - speed_ * g.speed;
                if (std::abs(speed_.value()) > 4) {  // a hard blow: a quarter faster back than it came
                    const f32 back = speed_ * -1.25 * time.rate;
                    a = above ? std::min(a.value(), back.value()) : std::max(a.value(), back.value());
                }
                if (std::abs(a.value()) <= 8 || frame_.pack->rest == Rest::Asleep) speed_ = 0, way_ = end;  // it lies there
                else push(&a, 9);
            }
        } else if (way_ >= ends[1] || way_ <= ends[0]) {  // pulled back to a little inside of the end
            const f32 back = way_ >= ends[1] ? (ends[1] - 0.0625) - way_ : (ends[0] + 0.0625) - way_;
            const SpringGains g = springGains(kEndFrequency, kEndDamping, time);
            const f32 a = g.way * back - speed_ * g.speed;
            push(&a, 9);
        }
        if (!body.signal) return;
        const f32 wanted = host.followed(*frame_.pack, body.signal);
        if (body.follows != 1) {
            steer(&wanted, 2);
            return;
        }
        const double perWay = body.spring * body.gain, perSpeed = time.seconds * perWay + body.gain;
        const double soft = 1.0 / (time.seconds * perSpeed + 1.0);
        const f32 a = soft * perWay * (wanted - way_) - perSpeed * soft * speed_;
        push(&a, 2);
    }
    void remember(JointMemory& m) const override { m[0] = way_, m[1] = speed_; }
    void recall(const JointMemory& m) override { way_ = m[0], speed_ = m[1]; }

protected:
    double speedAfter(const StepTime& time) const { return speed_ + f32(acceleration_ * time.seconds); }
    f32 way_, speed_, acceleration_;
    bool later_ = false;
};

// rt_dof_01
class HingeJoint final : public SingleJoint {
public:
    using SingleJoint::SingleJoint;

    void setSpeed(const Motion& m) override { speed_ = m.angular.z; }
    void setWay(const Motion& m) override { way_ = m.angular.z; }
    void springTo(const Pose& key, bool turn, bool, float frequency, float damping, uint8_t priority) override {
        f32 a = 0;
        if (turn) {  // 0x55710
            const SpringGains g = springGains(frequency, damping, {kStepSeconds, kStepRate});
            a = g.way * f32(axisAngle(key.turn).z - way_) - g.speed * speed_;
        }
        push(&a, priority);
    }
    void setBetween(const Pose& from, float part, const Pose& to, uint8_t priority) override {
        if (!takeOver(priority)) return;
        const f32 one = axisAngle(from.turn).z, two = axisAngle(to.turn).z;
        way_ = (two - one) * part + one;
        speed_ = 0;
        acceleration_ = 0;
    }
    void place(JointMemory& m, const StepTime& time, bool again) override {
        if (!again) {
            const double speed = time.seconds * acceleration_ + m[1];
            speed_ = speed;
            way_ = speed * travelTime(time, frame_, acceleration_ * acceleration_, kAngularLimit) + m[0];  // PS2 0x1787c0
            half_ = halfTurn(way_);
        }
        Pose& pose = frame_.pose;
        turnAbout(pose.turn, 2, half_);
        const V3 arm = rotate(pose.turn, frame_.body->jointOffset);
        const V3 axis = axisZ(pose.turn);
        pose.position += arm;
        m[2] = arm.x, m[3] = arm.y, m[4] = arm.z;
        m[5] = axis.x, m[6] = axis.y, m[7] = axis.z;
        frame_.speed.angular = {axis.x * speed_, axis.y * speed_, axis.z * speed_};
        frame_.speed.linear = cross(frame_.speed.angular, arm);
    }
    void residual(const JointMemory& m, const Motion& force, f32* out) const override {
        const V3 moved = cross(force.linear, {m[2], m[3], m[4]});
        const double x = force.angular.x - moved.x, y = force.angular.y - moved.y, z = force.angular.z - moved.z;
        out[0] = frame_.body->damping * speed_ - (x * m[5] + (m[7] * z + m[6] * y));
        if (stiffness_ != 0) out[0] += way_ * stiffness_;
    }
    void measure(JointWays& ways, const StepTime& time) const override {  // PS2 0x1786d0
        const Q4 turn = turnAhead(frame_, frame_.pose.turn, time);
        ways.arm = rotate(turn, frame_.body->jointOffset);
        ways.axes[0] = axisZ(turn);
    }
    Motion speedFrom(const JointWays& ways, const StepTime& time) const override { return turningAt(ways.axes[0] * speedAfter(time), ways.arm); }  // PS2 0x177ed0
    void leftOver(const JointWays& ways, const StepTime& time, const Motion& force, f32* out) const override {  // PS2 0x1789b0
        out[0] = f32(way_ * stiffness_) + f32(frame_.body->damping * speedAfter(time)) - static_cast<double>(dot(ways.axes[0], twistAt(force, ways.arm)));
    }

private:
    SineCosine half_{};  // of `way_`, as place() has it
};

V3 slideAxis(const Frame& frame, const Q4& turn) { return frame.body->alongX ? axisX(turn) : axisZ(turn); }
V3 slideAxis(const Frame& frame) { return slideAxis(frame, frame.pose.turn); }

// rt_dof_10
class SlideJoint final : public SingleJoint {
public:
    using SingleJoint::SingleJoint;

    void setSpeed(const Motion& m) override { speed_ = m.linear.z; }
    void setWay(const Motion& m) override { way_ = m.linear.z; }
    void place(JointMemory& m, const StepTime& time, bool again) override {
        if (!again) {
            const double speed = time.seconds * acceleration_ + m[1];
            speed_ = speed;
            way_ = speed * travelTime(time, frame_, acceleration_ * acceleration_, kLinearLimit) + m[0];  // PS2 0x178b20
        }
        Pose& pose = frame_.pose;
        const V3 axis = slideAxis(frame_);
        m[2] = axis.x, m[3] = axis.y, m[4] = axis.z;
        pose.position = {axis.x * way_ + pose.position.x, axis.y * way_ + pose.position.y, f32(axis.z * way_) + pose.position.z};
        pose.position += rotate(pose.turn, frame_.body->jointOffset);
        frame_.speed = {V3{axis.x * speed_, axis.y * speed_, axis.z * speed_}, {}};
    }
    void residual(const JointMemory& m, const Motion& force, f32* out) const override {
        out[0] = frame_.body->damping * speed_ - (force.linear.x * m[2] + m[3] * force.linear.y + m[4] * force.linear.z);
        if (stiffness_ != 0) out[0] += way_ * stiffness_;
    }
    void measure(JointWays& ways, const StepTime& time) const override { ways.axes[0] = slideAxis(frame_, turnAhead(frame_, frame_.pose.turn, time)); }  // PS2 0x178a60
    Motion speedFrom(const JointWays& ways, const StepTime& time) const override { return {ways.axes[0] * speedAfter(time), {}}; }  // PS2 0x177fb0
    void leftOver(const JointWays& ways, const StepTime& time, const Motion& force, f32* out) const override {  // PS2 0x178cd0: a slide has no spring
        out[0] = frame_.body->damping * speedAfter(time) - static_cast<double>(dot(ways.axes[0], force.linear));
    }
};

// rt_dof_03
class BallJoint final : public MovingJoint {
public:
    using MovingJoint::MovingJoint;

    int ways() const override { return 3; }
    void setSpeed(const Motion& m) override { speed_ = m.angular; }
    void setWay(const Motion& m) override { way_ = turnFrom(m.angular); }
    void springTo(const Pose& key, bool turn, bool, float frequency, float damping, uint8_t priority) override {
        V3 a;
        if (turn) a = springPull(axisAngle(turnFromTo(way_, key.turn)), speed_, frequency, damping);
        push(&a.x, priority);
    }
    void setBetween(const Pose& from, float part, const Pose& to, uint8_t priority) override {
        if (!takeOver(priority)) return;
        way_ = between(from.turn, part, to.turn);
        speed_ = {};
        acceleration_ = {};
    }
    f32* speeds() override { return &speed_.x; }
    f32* accelerations() override { return &acceleration_.x; }
    bool push(const f32* own, uint8_t priority) override {
        if (!takeOver(priority)) return false;
        acceleration_ = {own[0], own[1], own[2]};
        if (squared(&acceleration_.x, 3) >= 0.015625 || squared(&speed_.x, 3) >= 0.0625) wakeUp(frame_);
        return true;
    }
    void beginStep(Host& host, const StepTime& time) override {
        MovingJoint::beginStep(host, time);
        if (frame_.priority) acceleration_ = {};
        if (!time.laterRules || !frame_.active || frame_.endless || frame_.body->flags & FrameData::kNoEnds) return;
        const auto& ends = frame_.body->ends;
        const V3 stands = axisAngle(way_);
        std::array<f32, 3> goal{stands.x, stands.y, stands.z};
        bool beyond = false;
        for (size_t i = 0; i < 3; i++) {
            if (goal[i] > ends[i][1]) goal[i] = ends[i][1] - kLaterEndInset, beyond = true;
            else if (goal[i] < ends[i][0]) goal[i] = ends[i][0] + kLaterEndInset, beyond = true;
        }
        if (!beyond) return;
        V3 back = axisAngle(turnFromTo(way_, turnFrom({goal[0], goal[1], goal[2]})));
        const SpringGains g = springGains(kLaterEndFrequency, kLaterBallDamping, time);
        V3 a = back * g.way - speed_ * g.speed;
        normalize(back);
        a += (back * dot(a, back) - a) * 0.75;  // least aside from the way back
        push(&a.x, 9);
    }
    void remember(JointMemory& m) const override {
        m[0] = way_.w, m[1] = way_.x, m[2] = way_.y, m[3] = way_.z;
        m[4] = speed_.x, m[5] = speed_.y, m[6] = speed_.z;
    }
    void recall(const JointMemory& m) override {
        way_ = {m[0], m[1], m[2], m[3]};
        speed_ = {m[4], m[5], m[6]};
    }
    void place(JointMemory& m, const StepTime& time, bool again) override {
        if (!again) {
            speed_ = {time.seconds * acceleration_.x + m[4], f32(time.seconds * acceleration_.y) + m[5], f32(time.seconds * acceleration_.z) + m[6]};
            way_ = {m[0], m[1], m[2], m[3]};
            const double dt = travelTime(time, frame_, squared(acceleration_), kAngularLimit);  // PS2 0x178460
            turnByLocal(way_, {dt * speed_.x, dt * speed_.y, dt * speed_.z});
        }
        Pose& pose = frame_.pose;
        pose.turn = multiply(pose.turn, way_);
        const V3 arm = rotate(pose.turn, frame_.body->jointOffset);
        m[7] = arm.x, m[8] = arm.y, m[9] = arm.z;
        pose.position += arm;
        frame_.speed.angular = rotate(pose.turn, speed_);
        frame_.speed.linear = cross(frame_.speed.angular, arm);
    }
    void residual(const JointMemory& m, const Motion& force, f32* out) const override {
        const V3 turned = rotateBack(frame_.pose.turn, force.angular - cross(force.linear, {m[7], m[8], m[9]}));
        const f32 damping = frame_.body->damping;
        out[0] = speed_.x * damping - turned.x;
        out[1] = speed_.y * damping - turned.y;
        out[2] = speed_.z * damping - turned.z;
        if (stiffness_ > 0) {
            const V3 back = axisAngle(way_) * stiffness_;
            out[0] += back.x, out[1] += back.y, out[2] += back.z;
        }
    }
    void measure(JointWays& ways, const StepTime& time) const override {  // PS2 0x178030
        ways.axes = axesOf(turnAhead(frame_, frame_.pose.turn, time));
        ways.arm = fromAxes(ways.axes, frame_.body->jointOffset);
        ways.held = speed_ * static_cast<double>(frame_.body->damping);
        if (stiffness_ > 0) ways.held += axisAngle(way_) * static_cast<double>(stiffness_);
    }
    Motion speedFrom(const JointWays& ways, const StepTime& time) const override {  // PS2 0x178200
        return turningAt(fromAxes(ways.axes, speed_ + acceleration_ * static_cast<double>(time.seconds)), ways.arm);
    }
    void leftOver(const JointWays& ways, const StepTime& time, const Motion& force, f32* out) const override {  // PS2 0x178330
        const f32 damping = frame_.body->damping * time.seconds;
        const V3 left = ways.held - intoAxes(ways.axes, twistAt(force, ways.arm)) + acceleration_ * static_cast<double>(damping);
        out[0] = left.x, out[1] = left.y, out[2] = left.z;
    }

private:
    Q4 way_;
    V3 speed_, acceleration_;
};

// Turns about z, then about its own y (rt_dof_02)
class UniversalJoint final : public MovingJoint {
public:
    using MovingJoint::MovingJoint;

    int ways() const override { return 2; }
    void setSpeed(const Motion& m) override { speed_ = {m.angular.z, m.angular.y}; }
    void setWay(const Motion& m) override { way_ = {m.angular.z, m.angular.y}; }
    f32* speeds() override { return speed_.data(); }
    f32* accelerations() override { return acceleration_.data(); }
    const f32* angles() const override { return way_.data(); }
    bool push(const f32* own, uint8_t priority) override {
        if (!takeOver(priority)) return false;
        // The original looks at the acceleration before this one
        if (squared(acceleration_.data(), 2) >= 0.015625 || squared(speed_.data(), 2) >= 0.0625) wakeUp(frame_);
        acceleration_ = {own[0], own[1]};
        return true;
    }
    void beginStep(Host& host, const StepTime& time) override {
        MovingJoint::beginStep(host, time);
        if (frame_.priority) acceleration_ = {};
        const FrameData& body = *frame_.body;
        if (body.flags & FrameData::kNoEnds) {
            for (f32& w : way_) wrapAngle(w);
            return;
        }
        if (time.laterRules && frame_.endless) return;
        f32 pull[2];
        bool pulled = false;
        for (size_t i = 0; i < 2; i++) {
            const auto& ends = body.ends[2 - i];
            if (way_[i] >= ends[1] || way_[i] <= ends[0]) {
                const SpringGains g = time.laterRules ? springGains(kLaterEndFrequency, 1, time) : springGains(kEndFrequency, kEndDamping, time);
                const double inset = time.laterRules ? kLaterEndInset : 0.0625;
                const double back = way_[i] >= ends[1] ? (ends[1] - inset) - way_[i] : (ends[0] + inset) - way_[i];
                pull[i] = g.way * back - speed_[i] * g.speed;
                pulled = true;
            }
            if (pulled) push(pull, 9);
        }
    }
    void remember(JointMemory& m) const override { m[0] = way_[0], m[1] = way_[1], m[2] = speed_[0], m[3] = speed_[1]; }
    void recall(const JointMemory& m) override { way_ = {m[0], m[1]}, speed_ = {m[2], m[3]}; }
    void place(JointMemory& m, const StepTime& time, bool again) override {
        if (!again) {
            speed_ = {time.seconds * acceleration_[0] + m[2], f32(time.seconds * acceleration_[1]) + m[3]};
            const double dt = travelTime(time, frame_, squared(acceleration_.data(), 2), kAngularLimit);  // PS2 0x178f30
            way_ = {dt * speed_[0] + m[0], f32(dt * speed_[1]) + m[1]};
            half_ = {halfTurn(way_[0]), halfTurn(way_[1])};
        }
        Pose& pose = frame_.pose;
        turnAbout(pose.turn, 2, half_[0]);
        const V3 z = axisZ(pose.turn);
        turnAbout(pose.turn, 1, half_[1]);
        const V3 y = axisY(pose.turn);
        const V3 arm = rotate(pose.turn, frame_.body->jointOffset);
        m[4] = z.x, m[5] = z.y, m[6] = z.z;
        m[7] = y.x, m[8] = y.y, m[9] = y.z;
        m[10] = arm.x, m[11] = arm.y, m[12] = arm.z;
        pose.position += arm;
        frame_.speed.angular = {speed_[0] * z.x + y.x * speed_[1], f32(z.y * speed_[0]) + f32(y.y * speed_[1]), f32(z.z * speed_[0]) + f32(y.z * speed_[1])};
        frame_.speed.linear = cross(frame_.speed.angular, arm);
    }
    void residual(const JointMemory& m, const Motion& force, f32* out) const override {
        const V3 moved = cross(force.linear, {m[10], m[11], m[12]});
        const double x = force.angular.x - moved.x, y = force.angular.y - moved.y, z = force.angular.z - moved.z;
        const double damping = frame_.body->damping;
        out[0] = damping * speed_[0] - (m[6] * z + m[5] * y + x * m[4]);
        out[1] = damping * speed_[1] - (m[9] * z + m[8] * y + x * m[7]);
        if (stiffness_ != 0) out[0] += way_[0] * stiffness_, out[1] += way_[1] * stiffness_;
    }
    void measure(JointWays& ways, const StepTime& time) const override {  // PS2 0x178d30
        const Q4 turn = turnAhead(frame_, frame_.pose.turn, time);
        ways.arm = rotate(turn, frame_.body->jointOffset);
        ways.axes[1] = axisY(turn);
        Q4 first = turn;
        turnAbout(first, 1, -static_cast<double>(way_[1]));
        ways.axes[0] = axisZ(first);
    }
    Motion speedFrom(const JointWays& ways, const StepTime& time) const override {  // PS2 0x178e80
        return turningAt(ways.axes[1] * speedAfter(time, 1) + ways.axes[0] * speedAfter(time, 0), ways.arm);
    }
    void leftOver(const JointWays& ways, const StepTime& time, const Motion& force, f32* out) const override {  // PS2 0x179160
        const V3 twist = twistAt(force, ways.arm);
        for (size_t i = 0; i < 2; i++)
            out[i] = f32(way_[i] * stiffness_) + f32(frame_.body->damping * speedAfter(time, i)) - static_cast<double>(dot(ways.axes[i], twist));
    }

private:
    double speedAfter(const StepTime& time, size_t i) const { return speed_[i] + f32(acceleration_[i] * time.seconds); }
    std::array<f32, 2> way_{}, speed_{}, acceleration_{};
    std::array<SineCosine, 2> half_{};  // of `way_`, as place() has it
};

}  // namespace

bool MovingJoint::steer(const f32* own, uint8_t priority) {  // 0x1a8b90
    if (priority < frame_.priority) return false;
    const f32 gain = frame_.body->gain / (kStepSeconds * frame_.body->gain + 1.0);
    f32 a[6];
    const f32* now = speeds();
    for (int i = 0; i < ways(); i++) a[i] = (own[i] - now[i]) * gain;
    return push(a, priority);
}

void MovingJoint::stop() {  // 0x1d6990
    for (int i = 0; i < ways(); i++) accelerations()[i] = 0;
}

void MovingJoint::place(JointMemory&, const StepTime& time, bool) {
    frame_.speed = {};
    // HD 0x230778: a frame held fast in place of its own joint keeps the way from the hinge to its middle
    if (const V3& arm = frame_.body->jointOffset; time.laterRules && squared(arm) > 0) frame_.pose.position += rotate(frame_.pose.turn, arm);
}

void MovingJoint::beginStep(Host&, const StepTime& time) {  // 0x1a8b70
    stiffness_ = time.laterRules ? frame_.body->stiffness : f32(0);
    frame_.priority = frame_.driven;
    frame_.touched = false;
}

Motion MovingJoint::acceleration() const {  // 0x1d6db0
    if (!frame_.parent) return {};
    Motion out = jointOf(*frame_.parent).acceleration();
    out.linear += cross(out.angular, frame_.pose.position - frame_.parent->pose.position);
    return out;
}

double hingeLoad(const Frame& frame) {
    const Motion parent = jointOf(*frame.parent).acceleration();
    const V3 moved = parent.linear + cross(parent.angular, frame.parent->pose.position - frame.pose.position);
    const V3 turned = cross(moved, rotate(frame.pose.turn, frame.body->jointOffset));
    const V3 axis = axisZ(frame.pose.turn);
    return turned.z * axis.z + turned.y * axis.y + turned.x * axis.x;
}

void wakeUp(Frame& frame) {
    const Frame* top = &frame;
    while (top->parent) top = top->parent;
    if (top->pack->space) top->pack->space->wake(*top->pack);
}

void dropEnds(Frame& frame) {
    frame.endless = true;
    for (Frame* under : frame.children) dropEnds(*under);
}

void putAt(Frame& frame, const Pose& place) {
    frame.pose = place;
    if (!frame.parent) frame.pack->place = place;  // 0x1d6ef0
    jointOf(frame).putAt(place);
    if (frame.active) wakeUp(frame);
}

SpringGains springGains(double frequency, double damping, const StepTime& time) {
    const double f = kPerFrequency * frequency;
    return springOf({f * f * 0.25, f * 0.75 * damping}, time);
}

SpringGains springOf(const SpringGains& force, const StepTime& time) {
    const f32 way = force.way, speed = force.speed;
    const double reach = time.seconds * way + speed, soft = 1.0 / (time.seconds * reach + 1.0);
    return {soft * way, reach * soft};
}

V3 springPull(const V3& way, const V3& speed, double frequency, double damping) {
    const SpringGains g = springGains(frequency, damping, {kStepSeconds, kStepRate});
    return {g.way * way.x - g.speed * speed.x, f32(g.way * way.y) - g.speed * speed.y, f32(g.way * way.z) - f32(g.speed * speed.z)};
}

bool pushInWorld(Frame& frame, const Motion& acceleration, uint8_t priority) {
    MovingJoint& joint = jointOf(frame);
    switch (joint.kind()) {
        case JointKind::Free:
        case JointKind::Player:
        case JointKind::FreePoint: {  // which takes the first three
            Six own;
            put(own, acceleration);
            return joint.push(own.data(), priority);
        }
        case JointKind::Led: {  // in the axes in which it moves (0x1a5a10)
            const Pose& place = frame.body->fixedPlace ? frame.body->rest : frame.pack->place;
            const Q4 turn = frame.parent ? multiply(frame.parent->pose.turn, place.turn) : place.turn;
            Six own;
            put(own, {rotateBack(turn, acceleration.linear), rotateBack(turn, acceleration.angular)});
            return joint.push(own.data(), priority);
        }
        case JointKind::Ball: {
            const V3 own = rotateBack(frame.pose.turn, acceleration.angular);
            return joint.push(&own.x, priority);
        }
        case JointKind::Slide: {  // PS2 0x170df0, rt_dof_10
            const V3 axis = slideAxis(frame);
            const f32 a = dot(axis, acceleration.linear);
            return joint.push(&a, priority);
        }
        case JointKind::Hinge: {
            const V3 axis = axisZ(frame.pose.turn);
            const f32 own = axis.x * acceleration.angular.x + acceleration.angular.y * axis.y + acceleration.angular.z * axis.z;
            return joint.push(&own, priority);
        }
        default: return false;
    }
}

bool pushToSpeed(Frame& frame, const Motion& speed, uint8_t priority) {
    const auto rate = static_cast<double>(kStepRate);
    const auto missing = [&](const V3& to, const V3& now) {
        return V3{(static_cast<double>(to.x) - now.x) * rate, f32(static_cast<double>(to.y) - now.y) * rate, f32(static_cast<double>(to.z) - now.z) * rate};
    };
    return pushInWorld(frame, {missing(speed.linear, frame.speed.linear), missing(speed.angular, frame.speed.angular)}, priority);
}

std::unique_ptr<MovingJoint> makeJoint(JointKind kind, Frame& frame) {
    switch (kind) {
        case JointKind::Free: return std::make_unique<FreeJoint>(kind, frame);
        case JointKind::FreePoint: return std::make_unique<FreePointJoint>(kind, frame);
        case JointKind::Slide: return std::make_unique<SlideJoint>(kind, frame);
        case JointKind::Ball: return std::make_unique<BallJoint>(kind, frame);
        case JointKind::Universal: return std::make_unique<UniversalJoint>(kind, frame);
        case JointKind::Hinge: return std::make_unique<HingeJoint>(kind, frame);
        case JointKind::Led: return std::make_unique<LedJoint>(kind, frame);
        case JointKind::Player:  // no pack of the disc has one
        case JointKind::Rigid: break;
    }
    return std::make_unique<MovingJoint>(kind, frame);
}

}  // namespace rerun::physics
