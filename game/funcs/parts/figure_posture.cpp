// The posture of a figure in one step (dw_toon_controller_1, from 0x6d3f0 on): where nothing else has a say, its head and body give way to what pushes
// the car, its hands hold the steering wheel and its legs hang; then every joint is pushed there.
// The original also knows figures with a chest between body and arms ("0_Chest", +29). None on the disc has one, and none of that is here.
#include <algorithm>
#include <bit>

#include "funcs/figure.h"
#include "funcs/figure_joints.h"
#include "physics/soft_body.h"
#include "world/world.h"

namespace rerun::funcs {
using namespace figure;
using world::Pack;
using State = Car::State;

namespace {

constexpr double kPi = 3.1415927f, kTurn = 6.2831855f, kTwoTurns = 12.566371f, kTurnTimesPi = 19.73921f;

// ---- Towards a goal

// 0x66a30: a finger, an elbow, a knee or the steering wheel to that angle
void bend(const physics::Frame* frame, double angle, double seconds, double speed, double damping = 1) {
    if (!frame) return;
    if (kindOf(*frame) == JointKind::Hinge) {
        physics::JointMemory m{};
        physics::jointOf(*frame).remember(m);
        const physics::SpringGains g = physics::springGainsIn(seconds, damping);
        const f32 to = (angle - m[0]) * g.way - (m[1] - speed) * g.speed;
        frame->joint->push(&to, kPriority);
    } else if (kindOf(*frame) == JointKind::Ball) {
        const Now now = nowOf(*frame);
        const Q4 to{physics::cosine(angle * 0.5), 0, 0, physics::sine(angle * 0.5)};
        push(*frame, physics::springPullIn(axisAngle(turnFromTo(now.way.turn, to)), now.speed.angular, seconds, damping));
    }
}

// 0x66760: the head or a leg. `ahead`: a head does not look behind itself
void swing(const physics::Frame& frame, const TurnGoal& goal, const Q4& body, bool ahead) {
    const JointKind kind = kindOf(frame);
    if (kind != JointKind::Ball && kind != JointKind::Led) return;
    const Q4& own = frame.body->rest.turn;
    const Q4 rest = goal.fromRest ? own : multiply(body, own);
    const Now now = nowOf(frame);
    Q4 to = turnFromTo(rest, goal.turn);
    if (ahead) {
        V3 x = axisX(to);
        if (x.x < 0) {
            const V3 was = axisX(now.way.turn);
            if (was.y * x.y < 0) {  // it would turn through its back
                to = {};
                if (was.x > 0) turnAbout(to, 2, x.y > 0 ? 1.0 : -1.0);
            }
        }
        if (axisZ(to).z < 0) {
            x = axisX(to);
            if (x.x < 0.125) x.x = 0.125;
            to = along(x);
        }
    }
    const V3 left = now.speed.angular - goal.speed;
    if (kind == JointKind::Ball) return push(frame, physics::springPullIn(axisAngle(turnFromTo(now.way.turn, to)), left, goal.seconds, goal.damping));
    push(frame, {physics::springPullIn(-now.way.position, now.speed.linear, goal.seconds, goal.damping),
                 physics::springPullIn(axisAngle(turnOver(now.way.turn, to)), left, goal.seconds, goal.damping)});
}

struct Arm {
    const physics::Frame *upper, *lower, *hand;
};

// PS2 0x1e3550 and 0x1e6f30. Playback copies the goals, leaving the
// spring of the current pose in force, including for the elbows.
constexpr float kPoseFrequency = 6, kPoseDamping = 0.5f;

Q4 unitTurn(Q4 q) {
    const double scale = 1 / std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return {q.w * scale, q.x * scale, q.y * scale, q.z * scale};
}

// PS2 0x1e5b20 and 0x1e5820, body and head respectively.
bool limitLean(Q4& q) {
    const double v = q.x * q.x + q.y * q.y + q.z * q.z;
    const bool limited = q.w * std::abs(q.w) * 2.25 < v;
    if (limited) q.w = std::sqrt(v) * 1.5;
    q = unitTurn(q);
    return limited;
}

// HD 0x2c9b60, PS2 0x1e50f0. Twist depends on the height of
// the hand relative to the shoulder. The wrist returns to rest.
void laterArm(const Arm& arm, V3 local, double side, double elbow, double pitch) {
    if (arm.upper->priority >= kPriority) return;
    const V3 edge{0.707f, -side * 0.707f, 0};
    const double behind = dot(local, edge);
    if (behind < 0) local -= edge * behind;
    Q4 upper = physics::bringX(local);
    const double twist = -0.25 + (1 - local.z) * 0.5 * (2 + 0.25);
    turnAbout(upper, 0, side * std::clamp(twist, -0.125, 2.0));
    turnAbout(upper, 1, pitch);
    const auto pull = [](const physics::Frame& frame, const Q4& turn) {
        physics::jointOf(frame).springTo({{}, turn}, true, false, kPoseFrequency, kPoseDamping, kPriority);
    };
    pull(*arm.upper, upper);
    pull(*arm.lower, physics::turnFrom({0, 0, -side * elbow}));
    pull(*arm.hand, {});
}

// PS2 0x1e3aa0 uses the right arm's two lengths for both sides.
void wheelArm(const Arm& arm, const Arm& right, const V3& local, double side) {
    const double a = right.lower->body->rest.position.x + right.upper->body->jointOffset.x;
    const double b = -right.hand->body->rest.position.y - right.lower->body->jointOffset.y;
    if (a <= 0 || b <= 0) return;
    const double c = (a * a + b * b - squared(local)) / (2 * a * b);
    double elbow = 0, pitch = 0;
    if (c >= 0.75) {
        elbow = 2;
        pitch = 1;
    } else if (c > -1) {
        elbow = kPi - physics::arcCosine(c);
        pitch = elbow * b / (a + b);
    }
    laterArm(arm, local * (1 / (a + b)), side, elbow, pitch);
}

// 0x696a0. `body`: in the seat; `side`: which way the elbow bends; `follows`: the hand turns with the elbow
void reachOut(const Arm& arm, const PlaceGoal& goal, const Figure::Shared& nature, const Pose& body, const V3& shoulder, double side, bool follows) {
    if (arm.upper->priority >= kPriority) {
        if (arm.lower->priority < kPriority) bend(arm.lower, 0, goal.seconds, 0);
        return;
    }
    const Pose base = goal.fromRest ? arm.upper->body->rest : multiply(body, arm.upper->body->rest);
    V3 way = goal.place;
    if (!goal.fromShoulder) {
        const f32 y = goal.place.y + shoulder.y, z = goal.place.z + shoulder.z;
        way = {(goal.place.x + shoulder.x) - base.position.x, y - base.position.y, z - base.position.z};
    }
    const Q4 straight = bringXY(way, axisZ(goal.turn));
    Q4 upper = straight, hand = straight;
    const double far = way.z * way.z + way.y * way.y + way.x * way.x;
    f32 elbow;
    if (kindOf(*arm.lower) == JointKind::Slide) {
        elbow = goal.onWheel ? std::sqrt(far) - nature.reach : 0.0;
    } else {
        // The triangle of the two bones and the way
        const double a = nature.upperArm, b = nature.reach - a;
        const f32 c = ((a * a + b * b) - far) / (b * a + b * a);
        const double angle = c < 1.0 ? c <= -1.0 ? kPi : physics::arcTangent(std::sqrt((1.0 - c) * (1.0 + static_cast<double>(c))), c) : 0.0;
        elbow = (kPi - angle) * side;
        const Q4 half = turnFrom(axisZ(arm.lower->body->rest.turn) * f32(elbow * -0.5));
        upper = multiply(straight, half);
        if (!follows) hand = turnOver(half, straight);
    }
    bend(arm.lower, elbow, goal.seconds, 0);
    const auto turn = [&](const physics::Frame& frame, const Q4& rest, const Q4& to) {
        if (kindOf(frame) != JointKind::Ball) return;
        const Now now = nowOf(frame);
        push(frame, physics::springPullIn(axisAngle(turnFromTo(now.way.turn, turnFromTo(rest, to))), now.speed.angular, goal.seconds, goal.damping));
    };
    turn(*arm.upper, base.turn, upper);
    turn(*arm.hand, hand, goal.turn);
}

// ---- The whole figure

class Posture {
public:
    Posture(Moment& moment, bool handsFollow);
    void hatSwings();
    void runs();
    void ducks();
    void givesWay();
    void headLooks();
    void bodyLeans(bool throwing);
    void bobs();
    void handsHold();
    void pushBody();
    void pushArms();
    void throwByHand(const Figure::Sequence::Part&);
    void legsHang();
    void legsRun();
    void pushRest();

private:
    static constexpr double kLean = 0.375;  // the weight of all this

    Moment& now;
    Figure& self;
    const Figure::Shared& n;
    const physics::Frame &own, &seat, &head;
    FigurePose& pose;
    PlaceGoal& body;
    TurnGoal& headGoal;
    const V3 &carX, &carY, &carZ;
    std::array<Arm, 2> arms;
    std::array<const physics::Frame*, 2> fingers{}, thumbs{}, legs{}, shins{};
    std::array<bool, 2> handFollows;
    const bool over;  // the car lies on its side or roof

    // How it runs beside the ground when it has no wheel to hold. No car of the disc is so
    enum { Walks, Falls } gait = Walks;
    f32 tempo, pace, stride;

    V3 acceleration, bodyUp{0, 0, 1}, headUp;
    bool hard = false;  // pushed hard, or in one of the car's wilder states
    std::array<V3, 2> shoulders;
    Motion force;  // of its body
    std::array<f32, 2> knees{}, kneeSpeeds{};
    f32 kneeSeconds = 0.324999988f;
};

Posture::Posture(Moment& moment, bool handsFollow)
    : now(moment), self(moment.self), n(self.nature()), own(moment.own), seat(moment.seat), head(moment.head), pose(self.pose), body(pose.body), headGoal(pose.head),
      carX(moment.carAxes[0]), carY(moment.carAxes[1]), carZ(moment.carAxes[2]), handFollows{handsFollow, handsFollow}, over(moment.carAxes[2].z <= 0.375) {
    for (size_t i = 0; i < 2; i++) {
        const physics::Frame* arm = own.children[i];
        arms[i] = {arm, arm->children[0], arm->children[0]->children[0]};
        const auto& digits = arms[i].hand->children;
        if (digits.size() >= 2) fingers[i] = digits[0], thumbs[i] = digits[1];
        else if (digits.size() == 1) thumbs[i] = digits[0];
        legs[i] = own.children[3 + i];
        if (!legs[i]->children.empty()) shins[i] = legs[i]->children[0];
    }
}

void Posture::hatSwings() {
    // The hat, or what else it has on its head, swings back
    if (!self.animated && head.children.size() == 1 && kindOf(*head.children[0]) == JointKind::Ball) {
        const Now hat = nowOf(*head.children[0]);
        push(*head.children[0], physics::springPull(axisAngle(turnFromTo(hat.way.turn, {})), hat.speed.angular, 2, 1));
    }
}

void Posture::runs() {
    if (self.holds) return;
    const double dt = now.world.stepLength();
    if (now.state() != State::Gallop && now.state() != State::Flight) {
        const V3& speed = seat.speed.linear;
        const double ahead = speed.y * carX.y + speed.z * carX.z + carX.x * speed.x;
        const f32 fast = std::abs(ahead);
        if (fast > 0.5) {
            pace = std::clamp((ahead < 0 ? -1.0 : 1.0) * 0.375 + ahead * 0.125, -1.0, 1.0);
        } else {
            self.phase = ((self.phase > 0.5 ? 0.75 : 0.25) - self.phase) * dt + self.phase;
        }
        const double on = dt * pace + self.phase;
        const f32 most = 1.0 - (over ? 0.75 : 0.0), wide = fast * 0.0833333358f;
        stride = wide < most ? wide : most;
        self.phase = on - physics::toNearest(on - 0.5);
        tempo = (0.0625 - 0.25) * stride + 0.25;
    } else {
        gait = Falls;
        tempo = 0.25;
    }
}

void Posture::ducks() {
    if (now.carPack.player)
        if (const world::Camera* camera = now.world.cameraOf(&now.carPack)) {  // right behind its back: it ducks
            const double y = camera->place.position.y - own.pose.position.y, x = camera->place.position.x - own.pose.position.x;
            if (y * y + x * x < 0.5625) {
                if (body.weight < 1.0) body.weight = 1.0;
                body.turn = physics::bringZ({1, 0.25, 1});
            }
        }
}

// Head and body give way to what pushes the car
void Posture::givesWay() {
    acceleration = intoAxes(now.carAxes, now.push.linear + cross(now.push.angular, carZ));
    if (!over && (self.holds || gait != Falls)) {
        bodyUp = {carX.z, carY.z, carZ.z};
        turnAbout(bodyUp, 1, n.relaxed.x);
    }
    headUp = bodyUp;
    hard = !(acceleration.z * acceleration.z + acceleration.x * acceleration.x < 1024.0) || now.state() == State::FromCruise || now.state() == State::FromStop ||
           now.state() == State::Brake || now.carPack.damage != 0;
    const f32 gives = hard ? static_cast<double>(n.headGain) : n.headGain * 0.25;
    if (self.holds) {
        const double some = gives * 0.5;
        bodyUp = {bodyUp.x - acceleration.x * some, bodyUp.y - f32(acceleration.y * some), bodyUp.z - f32(acceleration.z * some)};
        headUp = {headUp.x - acceleration.x * gives, headUp.y - acceleration.y * gives, headUp.z - f32(acceleration.z * gives)};
    } else {
        const double some = gives * 0.25, more = gives * 0.375;
        bodyUp = {acceleration.x * some + bodyUp.x, f32(acceleration.y * some) + bodyUp.y, f32(acceleration.z * some) + bodyUp.z};
        headUp = {acceleration.x * more + headUp.x, f32(acceleration.y * more) + headUp.y, f32(acceleration.z * more) + headUp.z};
    }
    if (bodyUp.z < 0.125) bodyUp.z = 0.125;
    if (headUp.z < 0.125) headUp.z = 0.125;
}

void Posture::headLooks() {
    if (kLean < headGoal.weight) return;
    const bool wanted = headGoal.weight != 0;
    headGoal.weight = kLean;
    if (wanted) {
        rollUp(headGoal.turn, headUp);
        if (hard) headGoal.damping = 0.25;
    } else if (hard) {
        headGoal.turn = physics::bringZ(headUp);
        headGoal.damping = 0.25;
        headGoal.fromRest = over;
    } else {
        const Pack* target = now.target();
        // Numbers of the C library's kind made of the beat: a quarter of all beats
        const auto glance = [&] { return ((0xfffe9ec3u - static_cast<uint32_t>((now.halfBeats() + 1) >> 1) * 0xbc03u) & 0x30000) == 0; };
        if (target && (!(self.fumesUntil < now.world.time()) || glance())) {
            now.look(target->root().place().position, true, false);
        } else {
            headGoal.fromRest = true;
            const V3& speed = seat.speed.linear;
            V3 ahead{f32(carX.x * 4.0) + speed.x, f32(carX.y * 4.0) + speed.y, carX.z * 4.0 + speed.z};
            turnAbout(ahead, 2, now.car.car.steering * 1.25);
            V3 way = intoAxes(now.ownAxes, ahead);
            onlyAhead(way);
            headGoal.turn = bringXY(way, {now.ownAxes[0].z, now.ownAxes[1].z, now.ownAxes[2].z});
        }
    }
}

void Posture::bodyLeans(bool throwing) {
    // PS2 0x292490. Start the pose in car axes. Use the raw quaternion
    // for a sequence blend, then limit its lean in 0x1e5b20.
    if (self.holds && now.world.setup.rules.overdrive() && body.weight <= 0.0625) {
        body.weight = 0.0625;
        V3 load = acceleration;
        load.y *= 0.5;
        if (const double size = squared(load); size > 1024) load = load * (32 / std::sqrt(size));
        V3 lean;
        if (!over) lean = {carY.z * 0.5, (n.relaxed.x - now.car.car.tilt * 0.5 - carX.z) * 0.5, 0};
        const auto& beat = now.world.beat;
        if (beat.pulse() && beat.strength() != 0) {
            const int half = static_cast<int>(std::floor(beat.count() + 0.35f + 0.5f));
            const int axis = (half >> 4) & 3;
            if (axis < 3) lean[axis] += std::min(beat.strength(), 0.5f) * (half & 2 ? -0.125 : 0.125);
        }
        body.turn = {1, lean.x - now.car.car.steer * n.leanGain * 0.5 + load.y / 64, lean.y - load.x / 64, lean.z};
        body.place.z -= std::clamp(load.z / 128, -0.125, 0.0);
        body.seconds = 1 / kPoseFrequency;
        body.damping = kPoseDamping;
        if (!throwing) limitLean(body.turn);
        return;
    }
    if (!(kLean < body.weight)) {
        const bool wanted = body.weight != 0;
        body.weight = kLean;
        if (wanted) {
            rollUp(headGoal.turn, bodyUp);  // the head's, not its own: so in the original (0x6da9c)
        } else {
            if (self.holds) {
                if (const int32_t beat = now.halfBeats(); !(beat & 0x20) && (beat & 1)) {
                    const double strength = now.world.beat.strength(), by = (strength < 0.5 ? strength : 0.5) * 0.25;
                    if (beat & 0x40) bodyUp.x = by + bodyUp.x;
                    else bodyUp.y = beat & 2 ? by + bodyUp.y : bodyUp.y - by;
                }
                bodyUp.y = now.car.car.steering * n.leanGain + bodyUp.y;
            }
            body.turn = physics::bringZ(bodyUp);
            body.damping = 0.5;
            if (self.holds) {
                const auto shift = [&](double by, double least, double most) { return std::clamp<double>(f32(by * n.shiftGain), least, most); };
                body.place.y = body.place.y - shift(acceleration.y, -n.mostAside, n.mostAside);
                body.place.z = body.place.z - shift(acceleration.z, -n.mostDown, 0);
            }
        }
    } else if (!self.holds) {
        V3 x = axisX(body.turn);
        if (x.x <= 0.75) {
            x.x = 0.75;
            body.turn = along(x);
        }
    }
}

// Up and down, forth and back and round with each step
void Posture::bobs() {
    if (self.holds || gait != Walks) return;
    body.seconds = headGoal.seconds = tempo;
    body.damping = headGoal.damping = 1.0;
    const double up = stride * 0.125;
    const f32 aside = up, twist = (stride + 1.0) * 0.150000006f, nod = stride * 0.049999997f + 0.03f;
    const double s = physics::sine(self.phase * kTwoTurns), c = physics::cosine(self.phase * kTwoTurns);
    body.place.z = (c + 1.0) * up + body.place.z;
    body.speed.linear.z = body.speed.linear.z - s * up * pace * kTwoTurns;
    body.place.x = (c + 1.0) * aside + body.place.x;
    body.speed.linear.x = body.speed.linear.x - s * aside * pace * kTwoTurns;
    turnAbout(body.turn, 2, physics::cosine(self.phase * kTurn) * twist * kPi);
    body.speed.angular.z = body.speed.angular.z - physics::sine(self.phase * kTurn) * twist * pace * kTurnTimesPi;
    const double later = (self.phase - 0.75) * kTurn;
    const f32 w = physics::sine(later) * nod * pace * kTurnTimesPi;
    const V3 x = axisX(body.turn);
    body.speed.angular = {body.speed.angular.x - x.x * w, body.speed.angular.y - x.y * w, body.speed.angular.z - f32(x.z * w)};
    turnAbout(body.turn, 0, physics::cosine(later) * nod * kPi);
    headGoal.speed -= rotateBack(head.pose.turn, own.speed.angular);
}

void Posture::handsHold() {
    const bool laterWheel = self.holds && now.world.setup.rules.overdrive();
    const double weight = laterWheel ? 0.0625 : 0.125;
    for (size_t i = 0; i < 2; i++) {
        PlaceGoal& hand = pose.hands[i];
        const double side = kSides[i];
        const V3& hangs = arms[i].upper->body->rest.position;
        shoulders[i] = {body.place.x + hangs.x, body.place.y + hangs.y, body.place.z + hangs.z};
        if (weight < hand.weight) continue;
        hand.weight = weight;
        const V3 &x = now.ownAxes[0], &y = now.ownAxes[1], &z = now.ownAxes[2];
        if (self.holds) {
            if (laterWheel) {
                const V3 grip = point(now.wheel->pose, {n.handOnWheel.x, side * n.handOnWheel.y, n.handOnWheel.z});
                const Pose at = multiply(seat.pose, self.pack()->body->place);
                hand.place = pointBack(at, grip);
                hand.onWheel = true;
                const auto& palm = *arms[i].hand;
                const V3 joint = palm.pose.position - rotate(palm.pose.turn, palm.body->jointOffset);
                // 0x292490 closes both hands as soon as either reaches the wheel.
                if (squared(grip - joint) <= 0.040000003f) {
                    now.fingers.fill(kPi / 2);
                    now.thumbs.fill(kPi / 2);
                }
                continue;
            }
            const auto forth = [&](const V3& v) { return v.x * carX.x + v.y * carX.y + v.z * carX.z; };
            const double half = side * 0.375;
            if ((z.z > 0.125 && forth(x) <= 0) || forth({y.x * half + x.x, y.y * half + x.y, y.z * half + x.z}) <= 0) {
                now.point(i, {1, 0, -2}, 0.9f);  // turned away from the wheel
                continue;
            }
            handFollows[i] = false;
            const physics::Frame& wheel = *now.wheel;
            const V3 off = physics::softPoint(wheel, {}), ownOff = physics::softPoint(own, {});
            const V3 middle{f32(off.x - ownOff.x) + own.pose.position.x, f32(off.y - ownOff.y) + own.pose.position.y, f32(off.z - ownOff.z) + own.pose.position.z};
            const V3 d = rotate(wheel.pose.turn, {n.handOnWheel.x, side * n.handOnWheel.y, n.handOnWheel.z});
            const V3 grip = middle + d;
            hand.place = pointBack(seat.pose, grip) - shoulders[i];
            hand.seconds = body.seconds, hand.damping = body.damping;
            const f32 a = (d.z * carZ.z + d.x * carZ.x + d.y * carZ.y) * -side, b = (d.x * carY.x + d.z * carY.z + d.y * carY.y) * side;
            hand.turn = physics::bringXY({1, 0, 0}, {0, a, b});
            hand.fromShoulder = false, hand.fromRest = false, hand.onWheel = true;
            const physics::Frame& palm = *arms[i].hand;
            const V3 joint = palm.pose.position - rotate(palm.pose.turn, palm.body->jointOffset), to = grip - joint;
            const bool there = to.z * to.z + to.y * to.y + to.x * to.x <= static_cast<double>(0.2f) * 0.2f;
            now.fingers[i] = there ? 2.12057519f : 0.0f;
            now.thumbs[i] = there ? 1.570796371f : 0.0f;
        } else if (over) {
            hand.fromShoulder = false, hand.fromRest = false;
            hand.seconds = 0.125, hand.damping = 0.5;
            hand.turn = physics::along({0, 0, carY.z * side > 0.375 ? 1.0 : -1.0});
            const V3 far = axisX(hand.turn);
            hand.place = {far.x * now.reach, far.y * now.reach, far.z * now.reach};
        } else {
            const double at = i == 0 ? self.phase - physics::toNearest(self.phase) + 0.5 : static_cast<double>(self.phase);
            const f32 lift = stride * 0.85000002f + 0.40000001f;
            if (stride > 0.5) now.fingers[i] = now.thumbs[i] = 2.748893738f;
            V3 way{0.375, side * 0.2f, -1};
            turnAbout(way, 1, physics::cosine(at * kTurn) * lift);
            hand.turn = bringXY(way, {1, side * -0.25, 0});
            hand.seconds = tempo, hand.damping = 1.0;
            const double by = (0.95f - stride * 0.149999976f) / std::sqrt(way.y * way.y + way.z * way.z + way.x * way.x) * now.reach;
            hand.place = {way.x * by, way.y * by, way.z * by};
            hand.fromRest = true;
        }
    }
}

void Posture::pushBody() {
    const bool free = own.priority <= kPriority;
    if (free) {
        const Now is = nowOf(own);
        const physics::SpringGains g = physics::springGainsIn(body.seconds, body.damping);
        const auto pull = [&](const V3& way, const V3& fast) {
            return V3{g.way * way.x - g.speed * fast.x, f32(g.way * way.y) - f32(g.speed * fast.y), f32(g.way * way.z) - f32(g.speed * fast.z)};
        };
        force.angular = pull(axisAngle(turnOver(is.way.turn, body.turn)), is.speed.angular - body.speed.angular);
        force.linear = pull(body.place - is.way.position, is.speed.linear - body.speed.linear);
    }
    Pose& sits = self.pack()->body->place;
    sits.position.z = self.height;
    if (free && !self.holds) sits.position.z = sits.position.z + std::max(0.0, static_cast<double>(now.car.car.wheels[0].height));
    push(own, force);
}

void Posture::pushArms() {
    const Pose there{body.place + self.pack()->body->place.position, body.turn};
    for (size_t i = 0; i < 2; i++) {
        const auto& hand = pose.hands[i];
        if (hand.onWheel && now.world.setup.rules.overdrive()) {
            const auto local = pointBack(arms[i].upper->body->rest, pointBack({body.place, body.turn}, hand.place));
            wheelArm(arms[i], arms[0], local, kSides[i]);
        } else reachOut(arms[i], hand, n, there, shoulders[i], -kSides[i], handFollows[i]);
    }
    swing(head, headGoal, body.turn, true);
}

void Posture::throwByHand(const Figure::Sequence::Part& part) {
    // PS2 0x1f2560 blends components, choosing the sign by the scalar part.
    const auto& goal = part.pose.body;
    const double t = goal.weight, s = body.turn.w * goal.turn.w < 0 ? -t : t;
    const Q4& a = body.turn;
    const Q4& b = goal.turn;
    body.turn = unitTurn({(1 - t) * a.w + s * b.w, (1 - t) * a.x + s * b.x,
                          (1 - t) * a.y + s * b.y, (1 - t) * a.z + s * b.z});
    limitLean(body.turn);
    body.place = body.place * (1 - t);
    body.seconds = 1 / kPoseFrequency;
    body.damping = kPoseDamping;
    pushBody();
    Q4 look = turnFromTo(body.turn, part.pose.head.turn);
    const bool limited = limitLean(look);
    physics::jointOf(head).springTo({{}, look}, true, false, kPoseFrequency, limited ? 1 : kPoseDamping, kPriority);
    for (size_t i = 0; i < arms.size(); ++i) {
        V3 local = rotateBack(arms[i].upper->body->rest.turn, rotateBack(body.turn, part.pose.hands[i].place));
        normalize(local);
        const double elbow = (*part.elbows)[i];
        laterArm(arms[i], local, kSides[i], elbow, elbow * 0.25);
        now.fingers[i] = now.thumbs[i] = 0;
    }
}

void Posture::legsHang() {
    const Now is = nowOf(own);
    const V3& off = is.way.position;
    const bool kicks = axesOf(is.way.turn)[2].z <= 0 || off.y * off.y + off.z * off.z + off.x * off.x >= 0.105624989f;
    for (size_t i = 0; i < 2; i++) {
        TurnGoal& leg = pose.legs[i];
        if (!(0.125 < leg.weight)) {
            leg.weight = 0.125;
            if (kicks) {
                leg.turn = {};
                turnAbout(leg.turn, 0, kSides[i] * 0.125);
                leg.damping = 0.125, leg.seconds = 0.325f;
                leg.fromRest = true;
            } else {
                leg.seconds = body.seconds, leg.damping = body.damping;
                leg.fromRest = false;
                turnAbout(leg.turn, 1, n.relaxed.y);
                knees[i] = n.relaxed.z;
            }
        }
        if (kicks && kindOf(*legs[i]) == JointKind::Ball) {
            const double luck = f32(now.world.gestures().next() * static_cast<double>(now.world.stepLength()) * 3.05185094e-05f);
            physics::MovingJoint& joint = physics::jointOf(*legs[i]);
            const V3 w = rotateBack(nowOf(*legs[i]).way.turn, force.angular);
            f32* speed = joint.speeds();
            speed[0] = speed[0] - w.x * luck, speed[1] = speed[1] - w.y * luck, speed[2] = speed[2] - f32(w.z * luck);
        }
    }
    bend(now.wheel, f32(now.car.car.steering * 0.875), 0.0625, 0);
}

void Posture::legsRun() {
    for (size_t i = 0; i < 2; i++) {
        TurnGoal& leg = pose.legs[i];
        if (0.125 < leg.weight) continue;
        leg.weight = 0.125;
        leg.seconds = body.seconds;
        leg.fromRest = false;
        if (gait == Walks) {
            const double at = i == 0 ? static_cast<double>(self.phase) : self.phase - physics::toNearest(self.phase) + 0.5;
            leg.turn = {};
            const double bent = stride * 0.482300907f + 0.392699093f, e = (at - 0.25) * kTurn, u = at * kTurn;
            const f32 wide = stride * 0.928650439f + 0.196349546f;
            knees[i] = physics::cosine(e) * bent + bent;
            kneeSpeeds[i] = physics::sine(e) * pace * bent * -kTurn;
            turnAbout(leg.turn, 1, physics::cosine(u) * wide + stride * -0.375);
            leg.speed = rotateBack(leg.turn, -intoAxes(now.carAxes, own.speed.angular));
            leg.speed.y = leg.speed.y - physics::sine(u) * pace * wide * kTurn;
            leg.damping = 1.0, leg.seconds = tempo;
            kneeSeconds = tempo;
        } else {
            if (over) leg.fromRest = true;
            if ((self.phase < 0.5) != (i != 0)) {
                turnAbout(leg.turn, 1, -0.785398185f);
                knees[i] = 0.392699093f;
            } else {
                turnAbout(leg.turn, 1, 0.392699093f);
                knees[i] = std::bit_cast<float>(0x3f96cbe4u);
            }
        }
    }
}

void Posture::pushRest() {
    // 0x1e50f0 uses the arm spring for the fingers too.
    const bool later = self.holds && now.world.setup.rules.overdrive();
    const double seconds = later ? 1 / kPoseFrequency : 0.2f;
    const double damping = later ? kPoseDamping : 1;
    for (size_t i = 0; i < 2; i++) {
        bend(fingers[i], now.fingers[i], seconds, 0, damping);
        bend(thumbs[i], now.thumbs[i], seconds, 0, damping);
    }
    swing(*legs[1], pose.legs[1], body.turn, false);
    swing(*legs[0], pose.legs[0], body.turn, false);
    for (size_t i = 0; i < 2; i++) bend(shins[i], knees[i], kneeSeconds, kneeSpeeds[i]);
}

}  // namespace

void Figure::pushJoints(Moment& now, const Sequence::Part* part) {
    Posture all(now, !part);
    all.hatSwings();
    all.runs();
    all.ducks();
    all.givesWay();
    all.headLooks();
    const bool handThrow = part && part->elbows;
    all.bodyLeans(handThrow);
    all.bobs();
    if (handThrow) {
        all.throwByHand(*part);
    } else {
        all.handsHold();
        all.pushBody();
        all.pushArms();
    }
    if (holds) all.legsHang();
    else all.legsRun();
    all.pushRest();
}

}  // namespace rerun::funcs
