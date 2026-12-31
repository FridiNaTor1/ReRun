#include "physics/car.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"

namespace rerun::physics {
namespace {

// Settings of the original (pita's console variables)
constexpr float kHeightDecay = 0.5f;     // wheel_height_decay, 0x2b2d08
constexpr float kHeightFollows = 16.0f;  // wheel_height_kd, 0x2b2d0c
constexpr float kTurnDecay = 0.5f;       // wheel_w_decay, 0x2b2d10
constexpr float kRestDepth = 0.5f;       // CarWheelRestPdis, 0x2b2d14
constexpr float kTurnInFlight = 8.0f;    // in_flight_wheel_w_gain, 0x2b2d18
constexpr int kAccelerates = 48;         // state_accelerate_duration, 0x2b2d1c
constexpr float kFriction = 24.0f;       // friction_base, 0x2b2d20
constexpr float kBrakes = 0.75f;         // brake_threshold, 0x2b2d2c
constexpr float kTurns = 0.75f;          // turn_threshold, 0x2b2d30
// Frequency and damping of springs
constexpr float kYaw[] = {12.0f, 1.0f};    // 0x2b2d34
constexpr float kPitch[] = {2.5f, 1.0f};   // 0x2b2d3c
constexpr float kRoll[] = {4.5f, 1.0f};    // 0x2b2d44
constexpr float kFlight[] = {2.0f, 1.0f};  // carKAngGallup, 0x2b2d4c

// By difficulty; two rows: computer cars, players
constexpr float kGrip[2][3] = {{0.5f, 1.25f, 3.0f}, {1.0f, 1.0f, 1.5f}};       // 0x280c98
constexpr float kEngine[2][3] = {{0.5f, 1.0f, 2.0f}, {0.675f, 1.0f, 1.75f}};   // 0x280c50
constexpr float kStick[2][3] = {{0.62f, 1.0f, 6.0f}, {1.5f, 0.75f, 2.0f}};     // 0x280c80
constexpr float kDrag[3] = {0.75f, 1.0f, 1.0f};   // 0x280c68
constexpr float kBrake[3] = {2.0f, 1.5f, 2.0f};   // 0x280c74
constexpr float kLean[3] = {1.5f, 1.25f, 1.0f};   // 0x280cb0
constexpr float kSoft[3] = {1.0f, 1.0f, 1.5f};    // 0x280cbc
// Without and with kDisableStickiness
constexpr float kGripLoose[2] = {1.0f, 0.0625f};  // 0x280c38
constexpr float kYawLoose[2] = {1.0f, 0.25f};     // 0x280c40
constexpr float kTiltLoose[2] = {1.0f, 0.5f};     // 0x280c48

constexpr float kPi = 3.14159274101257324f, kTwoPi = 6.28318548202514648f;  // 0x27b560, 0x27afac
constexpr float kRadians = 0.0174532923847436905f;
constexpr uint8_t kNoMaterial = 2;  // what a wheel has that touches nothing (0x1a00cd)
constexpr uint8_t kMarkTicks = 0x30;

// 0x19e9f0: an acceleration that stops this speed, as far as the tyres hold. False: they don't.
bool hold(f32& out, const SpringGains& gains, double speed, double most) {
    if (std::abs(speed * gains.speed) <= most) {
        out = -(speed * gains.speed);
        return true;
    }
    out = speed < 0 ? most : -most;
    return false;
}

}  // namespace

CarControl CarControl::lasting(double seconds, uint8_t priority, bool later) {
    CarControl c;
    const f32 whole = seconds * 15.0;
    const int32_t time = later ? static_cast<int32_t>(std::min(static_cast<double>(whole) + 0.5, 1e6)) : toNearest(seconds * 15.0);
    c.time = static_cast<uint8_t>(time > 0xfe ? 0xff : time < 1 ? (seconds > 0 ? 1 : 0) : time);
    c.priority = priority;
    return c;
}

bool Car::set(const CarControl& to) {
    if (to.priority < control.priority) return false;
    if (!to.time) {
        control = {};
        return true;
    }
    control = to;
    if (control.flags & CarControl::kDisableDriving) control.flags |= CarControl::kDisableStickiness;
    if (control.flags & CarControl::kDisableStickiness) control.flags |= CarControl::kDisableFlightStabilizer;
    return true;
}

void Car::forgetContacts() {
    for (Wheel& w : wheels) {
        w.material = 0;
        w.edge = false;
        w.press = w.arm = {};
        w.weight = 0;
        w.on = nullptr;
    }
}

void Car::activate(bool on) {
    braking = 0;
    touches = false;
    for (Wheel& w : wheels) w.mark = 0;
    state = CarState::Flight;
    sliding = 0;
    ground = {};
    stunts.stock = stunts.shield = 0;  // HD 0x288100
    if (!on) {
        control = {};
        for (Wheel& w : wheels) w.frame = nullptr, w.hangs = w.hung = {}, w.swings = {};
        return;
    }
    for (Frame* child : frame->children) {
        if (child->body->tag != kWheelFrame) continue;
        const V3& rest = child->body->rest.position;
        Wheel& w = wheels[static_cast<size_t>((rest.x > 0 ? kFront : 0) + (rest.y > 0 ? kLeft : 0))];
        if (!w.frame) w.frame = child;  // a second one there is left alone
    }
    forgetContacts();
}

Answer Car::contact(const Contact& c, const V3& up, bool later) {
    touches = true;
    const Shape& shape = *c.form;
    if (shape.type != kWheelShape) {
        if (c.normal.z > 0.5) stunts.stood = true;  // HD 0x288b48: it lies on something
        return Answer::Go;
    }
    if (c.otherForm->flags & Shape::kPlain) return Answer::Ignore;
    if (later && c.otherForm->type == kWheelShape) return Answer::Ignore;  // no wheel stands on another car's wheel
    if (later) return standsOn(c, up), Answer::Ignore;
    f32 depth = c.depth;
    V3 n = c.normal;
    if (n.y * up.y + n.z * up.z + up.x * n.x <= 0.125) {
        // Not the ground, unless the car lies on its back: then from the other side
        const V3 roof = axisZ(frame->pose.turn);
        if (!(roof.z * n.z + roof.y * n.y + n.x * roof.x < -0.875)) return Answer::Ignore;
        depth = shape.radius;
        n = -n;
    }
    const V3 middle = middleOf(shape);
    Wheel& w = wheels[static_cast<size_t>((middle.x > 0 ? kFront : 0) + (middle.y > 0 ? kLeft : 0))];
    Frame* on = c.other;
    const Frame* top = on;
    while (top->parent) top = top->parent;
    if (top->pack->still) on = nullptr;
    double nz = n.z;
    if (on && !isFixed(*on)) {
        const double x = up.x + n.x, y = n.y + up.y;
        n.z = n.z + up.z;
        n.x = x * 0.5;
        n.y = y * 0.5;
        nz = n.z * 0.5;
    }
    const f32 pressZ = nz * c.depth;
    w.press = {n.x * c.depth + w.press.x, n.y * c.depth + w.press.y, pressZ + w.press.z};
    if (w.material && !(w.depth < c.depth)) return Answer::Ignore;
    w.depth = depth;
    w.point = c.middle;
    w.on = on;
    w.material = static_cast<uint8_t>(c.otherMaterial + 1);
    return Answer::Ignore;
}

// HD 0x28a8a0 to 0x28afdc
void Car::stunt(const CarStep& s, CarHost& host, bool stands) {
    const bool stood = std::exchange(stunts.stood, false), helpless = control.flags & CarControl::kDisableDriving;
    if (!s.player) return;  // the computer's cars never do any
    const Stunts::Begins begins = stunts.begin(wish, helpless);
    if (helpless || !(stands || stood)) return;
    if (begins.boost) {  // and nothing else in the same step
        stunts.stock--;
        boost(*this);
        host.did(Stunt::Boost);
        return;
    }
    if (!begins.up && !begins.left) return;
    const Axes axes = axesOf(frame->pose.turn);
    if (begins.up > 0) {
        if (stunts.stock < Stunts::kMost) stunts.stock++;
        throwOver(*this, axes[0], 1, 0.875, true, s.up, s.gravity.z);
        host.did(Stunt::Flip);
    } else if (begins.up < 0) {
        throwOver(*this, {}, 0.875, 1, false, s.up, s.gravity.z);
        host.did(Stunt::Hop);
    } else {
        throwOver(*this, axes[1] * (begins.side * 1.375), 0.875, 0.875, true, s.up, s.gravity.z);
        stunts.protect(1.625);
        host.did(Stunt::Dodge);
    }
    stunts.doing = true;
}

// Whoever has a camera steers by it in the air: the car turns to where that looks, and with a pedal flies there too (HD 0x28c000 to 0x28c1a8)
bool Car::steerInAir(const CarStep& s, double drive) {
    if (!s.camera || !(axisZ(frame->pose.turn).z > 0.25) || !(std::abs(steer) > 0.75 || std::abs(tilt) > 0.5)) return false;
    Q4 want = *s.camera;
    V3 over;
    const f32 angle = turnBetween(axisZ(want), {0, 0, 1}, over);
    if (angle > 0) want = multiply(turnFrom(over), want);
    turnAbout(want, 2, steer * 1.5);
    turnAbout(want, 1, std::min(-tilt - 0.125, 0.0));
    const SpringGains spring = springGains(1.5, 1.25, s.time);
    const V3 turning = axisAngle(turnOver(frame->pose.turn, want)) * spring.way - frame->speed.angular * spring.speed;
    V3 pull;
    if (std::abs(drive) > 0.5) pull = (axisX(want) * (drive * 64.0) - frame->speed.linear) * 0.5, pull.z = 0;
    const FrameData& whole = wholeBody(*frame);
    if (std::sqrt(squared(turning)) + std::sqrt(squared(pull)) >= 0.25)
        Push::add(*frame, {pull * static_cast<double>(whole.bundledMass), turning * static_cast<double>(whole.bundledInertia)});
    return true;
}

// Coming down it turns its roof up until it lands, on the way that costs it less (HD 0x28c1ac)
void Car::level(const CarStep& s) {
    if (frame->priority) return;
    const V3 fall = frame->speed.linear, spin = frame->speed.angular;
    if (!(fall.z <= 2)) return;
    Ray ray;
    ray.from = frame->pose.position;
    ray.along = {0, 0, -1};
    ray.length = 28;
    ray.onlyFixed = true;
    ray.meets = {false, false, false, true};
    ray.thick = 1;
    ray.later = true;
    RayHit hit;
    if (!frame->pack->space->ray(ray, hit)) return;
    // How high it will be after a quarter of a second and after a second, and where between them it is down
    const double soon = hit.way + fall.z * 0.25 + s.gravity.z * 0.03125, later = hit.way + static_cast<double>(fall.z) + s.gravity.z * 0.5;
    if (later >= 0 || soon <= later) return;
    const double time = std::max(0.25 + 0.75 * (soon / (soon - later)), 0.125);
    V3 way;
    const double angle = turnBetween(axisZ(frame->pose.turn), s.up, way);
    V3 want = way * (1.0 / time);
    if (angle >= 0.03125) {
        const V3 other = way * ((1.0 - kTwoPi / angle) / time);
        const auto costs = [&](const V3& to) { return squared(to - spin) * (dot(to, spin) >= 0 ? 1.0 : 4.0); };
        if (costs(want) > costs(other)) want = other;
    }
    const FrameData& whole = wholeBody(*frame);
    const V3 turning = (want - spin) * 2.0;
    if (std::sqrt(squared(turning)) >= 0.25) Push::add(*frame, {{}, turning * static_cast<double>(whole.bundledInertia)});
}

void Car::step(const CarStep& s, CarHost& host) {
    Pack& pack = *frame->pack;
    const Axes axes = axesOf(frame->pose.turn);
    const V3 &ahead = axes[0], &roof = axes[2], &velocity = frame->speed.linear;
    const double dt = s.time.seconds;
    ground = {};
    std::array<bool, 4> slides{}, holds{};  // wheels that leave marks, wheels that never do
    const f32 speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);

    // Computer cars get better tyres (0x19fe06). Later theirs only hold by the difficulty (HD 0x289dec)
    f32 tyres = 1.0, helped = 1.0, sticks = 1.0;
    const bool later = s.stunts, stiff = control.flags & CarControl::kStiff;
    if (later) {
        sticks = s.traction;
    } else if (!s.player) {
        tyres = 1.5;
        helped = 1.25 * power;
        sticks = 1 > power ? 1.0 : static_cast<double>(power);
        if (s.boss) {
            helped = helped * 1.25;
            tyres = 1.5 * 1.25;
            sticks = sticks * 1.75;
        }
    }

    std::array<V3, 3> shape;  // where the front, the middle and the back of its body go
    f32 nod = data.nod;
    noise = {};
    // In the later versions the brake alone makes it slide, and drives it backwards only once it is slow
    f32 turn = steer, drive = later ? thrust : f32(thrust - reverse), brake = later ? reverse : f32(thrust * reverse);
    const f32 forward = velocity.y * ahead.y + velocity.z * ahead.z + ahead.x * velocity.x;
    // Steering on the spot moves it on a little (0x19feee)
    if (speed < 6 && forward >= -0.75 && std::abs(drive) <= 0.125 && std::abs(turn) > 0.75) drive = 0.375;
    if (later) {  // HD 0x289ec4
        const double most = std::abs(turn) * 8.0;
        if (stunts.backs ? forward > 18 - most : speed <= 16 - most && reverse >= 0.5 && drive < 0.5) stunts.backs = !stunts.backs;
        if (stunts.backs) drive = drive - reverse, brake = 0;
    }
    // Turning round out of driving backwards (0x19ff4c)
    if (!later && state != CarState::Spinout && forward < -0.75 && forward > -16 && std::abs(turn) >= 0.875 && drive <= -0.875) {
        const f32 length = pack.space->softBodies().shape(*frame)->half.x;
        shape[0] = {length * 0.125, length * turn * 0.25, length * 0.5};
        shape[1] = shape[0] * 0.25;
        turn = turn * 2.5;
        if (forward < -8) drive = drive * 0.5;
        holds[0] = holds[kLeft] = true;
    }
    steering = turn * helped;
    const f32 wheelTurn = data.steering * kRadians * steering * 0.375;

    // ---- The wheels, and the ground under all of them
    V3 press;
    f32 deepest;
    Frame* on = nullptr;
    V3 onPoint;
    uint8_t material = kNoMaterial;
    Motion under;
    for (size_t i = 0; i < wheels.size(); i++) {
        Wheel& w = wheels[i];
        const size_t front = i & kFront;
        const auto freely = [&] { w.speed = (drive * kTurnInFlight - kTurnDecay * w.speed) * dt + w.speed; };
        if (!w.material) {
            w.height = (1.0 - dt * kHeightDecay) * w.height;
            freely();
        } else {
            w.height = ((w.depth - kRestDepth) - w.height) * dt * kHeightFollows + w.height;
            const V3 arm = w.point - frame->pose.position;
            if (state == CarState::FromStop) {
                freely();
            } else {
                const V3 v = cross(frame->speed.angular, arm) + velocity;
                w.speed = v.y * ahead.y + v.z * ahead.z + ahead.x * v.x;
                if (w.on && w.on->active) {
                    const V3 u = speedAt(*w.on, w.point);
                    w.speed = w.speed - (u.y * ahead.y + u.z * ahead.z + ahead.x * u.x);
                }
            }
            if (w.on && pack.kind == static_cast<uint8_t>(PackKind::Car)) {
                const Frame* top = w.on;
                while (top->parent) top = top->parent;
                Pack& other = *top->pack;
                if (other.added && other.wanted && other.kind == static_cast<uint8_t>(PackKind::Car)) host.stoodOn(pack, other);
            }
            const V3& p = w.press;
            const double part = w.depth / (std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z) + 0.000244140625);
            const f32 y = part * p.y, z = part * p.z;
            press = {press.x + part * p.x, press.y + y, press.z + z};
            if (w.depth > deepest) {
                on = w.on;
                onPoint = w.point;
                material = static_cast<uint8_t>(w.material - 1);
                deepest = w.depth;
                under = {};
                if (on && on->active && isFixed(*on)) under = {speedAt(*on, frame->pose.position), on->speed.angular};
            }
        }
        w.angle = data.wheel[front] * w.speed * dt + w.angle;
        while (std::abs(w.angle) > kPi) w.angle = w.angle > 0 ? w.angle - kTwoPi : w.angle + kTwoPi;

        if (!w.frame || s.wheelsLocked || jointOf(*w.frame).kind() != JointKind::Led) continue;
        Pose pose;
        if (wheelTurn != 0) turnAbout(pose.turn, 2, front ? wheelTurn : f32(wheelTurn * -0.5));
        turnAbout(pose.turn, 1, w.angle);
        const auto& ends = w.frame->body->ends[2];
        if (ends[0] > w.height) w.height = ends[0];
        else if (w.height > ends[1]) w.height = ends[1];
        pose.position.z = w.height;
        jointOf(*w.frame).putAt(pose);
    }

    bool flies = false;
    if (deepest <= 0) {
        touches = false;
        if (!(control.flags & CarControl::kDisableFlightStabilizer)) {
            deepest = kRestDepth;
            press = s.up;
            flies = true;
        }
    } else {
        touches = true;
        if (control.flags & CarControl::kEndsOnGround && control.passed >= (s.stunts ? 5 : 2)) set(CarControl::lasting(0, 2));
    }

    // The later versions know no other forces in the air than gravity, and what turns it for the landing
    bool falls = false;
    const bool skids = control.flags & CarControl::kDisableStickiness || (later && !s.player && stunts.hit);  // HD 0x28a920
    Footing footing;
    if (s.stunts) {
        const auto touching = std::count_if(wheels.begin(), wheels.end(), [](const Wheel& w) { return w.material != 0; });
        if (touching) footing = this->footing();
        swingWheels(s, turnsPerWay(s, drive, brake, sticks));
        const bool stood = stunts.stood;
        stunt(s, host, touching > 0);
        // HD 0x28afe0: on its roof it throws itself up, whoever drives it
        if (!stunts.hit && stunts.lies && !touching && roof.z < 0) throwOver(*this, {}, 0.875, 0.5, false, s.up, s.gravity.z);
        falls = !touching || control.flags & CarControl::kDisableDriving;
        if (falls) {
            deepest = 0, flies = false;
            if (!stood && !(control.flags & CarControl::kDisableFlightStabilizer) && (s.player || sticks > 3) && !steerInAir(s, static_cast<double>(drive) - brake)) level(s);
        } else if (touching >= std::count_if(wheels.begin(), wheels.end(), [](const Wheel& w) { return w.frame != nullptr; })) {
            stunts.doing = false;  // HD 0x28b120
        }
    }

    CarState next = state;
    if (!(deepest > 0)) {
        next = control.flags & CarControl::kHolds ? CarState::Cruise : CarState::Flight;
        if (falls) nod = data.nodInAir;
    } else {
        const size_t level = s.difficulty, who = s.player;
        const Materials::Material& floor = s.materials->list.at(material);
        const f32 friction = s.materials->friction[0][floor.friction];
        const bool loose = skids;
        const f32 stick = loose ? 0.0 : kStick[who][level] * s.materials->stick[0][floor.stick] * sticks;

        // The plane it drives on: z up from the ground, x ahead
        Axes way;
        way[2] = press;
        normalize(way[2]);
        const V3& n = way[2];
        way[0] = n.z * roof.z + n.y * roof.y + n.x * roof.x > 0.25 || speed <= 4 ? ahead : velocity;
        straighten(way, 2, 0);
        if (!flies) ground = n;
        const V3 slip = intoAxes(way, velocity - under.linear);
        const V3 spin = intoAxes(way, frame->speed.angular - under.angular);

        if (drive < 0 && (later ? forward > 6 || !stunts.backs : braking < (reverse > 0.5 ? 7 : 16))) {
            if (std::abs(drive) > brake) brake = std::abs(drive);
            drive = 0;
        }
        if (brake > 0.25)
            for (Wheel& w : wheels) w.speed = 0;
        f32 grip = static_cast<double>(kGripLoose[loose]) * kGrip[who][level] * data.grip * friction * tyres * helped * kFriction;

        // ---- What it does (0x1a0bff)
        const auto begin = [&](CarState to) {
            next = to;
            since = 0;
        };
        const bool eighth = !(s.ticks & 7);
        double bobs = 0;  // to the music
        const auto raise = [&](const std::array<f32, 3>& by) {
            for (size_t i = 0; i < 3; i++) shape[i].z += by[i];
        };
        if (flies && state != CarState::Spinout) {
            next = control.flags & CarControl::kHolds ? CarState::Cruise : CarState::Gallop;
            nod = data.nodInAir;
        } else {
            bool settled = false;
            switch (state) {
                case CarState::Gallop:
                case CarState::Flight:
                case CarState::Rest:
                    next = CarState::Rest;
                    bobs = 0.125;
                    if (speed > (later ? 6.5 : 4)) begin(CarState::Cruise), settled = true;
                    else if (drive > 0.75) begin(CarState::FromStop), settled = true;
                    break;
                case CarState::Spinout:
                    if (later ? brake < kBrakes || speed < 20 : std::abs(steer) < kTurns || brake < kBrakes || speed < 12)
                        begin(!(drive > 0.75) ? CarState::Cruise : forward < (later ? 6.5 : 4) ? CarState::FromStop : CarState::FromCruise);
                    break;
                case CarState::FromStop:
                case CarState::FromCruise: {
                    noise.starts = state == CarState::FromStop;
                    slides[0] = slides[kLeft] = true;
                    if (eighth) since++;
                    const double left = 1.0 - forward / data.topSpeed;
                    const double most = 0.25 > left ? 0.25 : left;
                    const int32_t last = std::clamp(later ? static_cast<int32_t>(32 * most) : toNearest(kAccelerates * most), 8, 255);
                    if (since >= last) begin(CarState::Cruise);
                    else if (drive < 0.75) begin(CarState::Rest);
                    bobs = 0.25;
                    raise(data.speedingUp);
                    nod = data.nodSpeedingUp;
                    break;
                }
                case CarState::Cruise:
                    bobs = 0.25;
                    if (!(s.ticks & (later ? 0xf : 0x1f))) since++;
                    if (speed < (later ? 6 : 3)) {
                        begin(CarState::Rest);
                    } else if (brake > kBrakes) {
                        begin(CarState::Brake);
                    } else {
                        if (drive > 0.75) {
                            if (since > 1) next = later && forward < 6.5 ? CarState::FromStop : CarState::FromCruise;
                            since = 0;
                        }
                        if (std::abs(turn) > kTurns) next = CarState::Turn;
                    }
                    break;
                case CarState::Brake:
                    if (speed < (later ? 6 : 3)) begin(CarState::Rest);
                    else if (brake < kBrakes) begin(CarState::Cruise);
                    slides[kFront] = slides[kFront + kLeft] = true;
                    bobs = 0.25;
                    raise(data.braking);
                    nod = data.nodBraking;
                    break;
                case CarState::Turn:
                    since = 0;
                    if (later && brake > kBrakes) next = CarState::Brake;
                    else if (std::abs(turn) < kTurns) next = CarState::Cruise;
                    bobs = 0.125;
                    nod = data.nodInTurns;
                    break;
                case CarState::Spawned:
                case CarState::RapidFall: break;
            }
            if (!settled && (next == CarState::Turn || next == CarState::Brake) && std::abs(turn) > kTurns && brake > kBrakes &&
                (later ? speed > 20 && std::abs(drive) < 0.75 : speed > 12) && !(control.flags & CarControl::kHolds))
                next = CarState::Spinout;
            for (size_t i = 0; i < 3; i++) shape[i].y = data.swell[i] + data.swell[i] + shape[i].y;
            for (size_t i = 0; i < 3; i++) shape[i].z = data.swell[i] + data.swell[i] + shape[i].z;
            if (s.player && touches) {
                if (next == CarState::FromStop || next == CarState::FromCruise)
                    later ? host.shake(pack, 0, 0.25f, 0.125f, 2) : host.shake(pack, 0.0625f, 0.125f, 0.25f, 2);
                if (next == CarState::Spinout) later ? host.shake(pack, 0.625f, 0.375f, 0.125f, 2) : host.shake(pack, 0, 0.325f, 0.25f, 2);
            }
        }

        if (s.beatPlays && toNearest(static_cast<double>(s.beatCount) + s.beatCount - 0.5) & 1)
            shape[1].z = shape[1].z - bobs * (0.375 < s.beatStrength ? 0.375 : static_cast<double>(s.beatStrength)) * 0.75;

        if (later) {
            drives(s, host, footing, floor, drive, brake, sticks, next, slides);
        } else {
            // ---- Forces, as accelerations in the axes of the way (0x1a1128)
            V3 force, torque;
            const SpringGains hover = springGains(3, 1, s.time);
            const SpringGains roll = flies ? springGains(kFlight[0], kFlight[1], s.time) : springGains(kRoll[0], kRoll[1], s.time);
            const SpringGains pitch = flies ? roll : springGains(kPitch[0], kPitch[1], s.time);
            const SpringGains yaw = springGains(kYaw[0], kYaw[1], s.time);
            force.z = (deepest - kRestDepth) * hover.way - hover.speed * slip.z;
            f32 yawSpeed, squat;
            if (state != CarState::Spinout) {
                const f32 fast = 32 < std::abs(slip.x * 1.5) ? 32.0 : std::abs(slip.x * 1.5);
                const double straight = 1.0 - thrust * 0.375, side = slip.x < 0 ? -1 : 1;
                grip = (1.0 - std::abs(thrust) * 0.5) * grip;
                yawSpeed = std::sqrt(fast) * steering * straight * side * data.steering * tyres * 0.015625;
                if (brake > 0) {
                    if (hold(force.x, hover, slip.x, f32(kBrake[level] * data.brake * brake * helped))) {
                        if (braking < 16) braking = static_cast<uint8_t>(braking + 4);
                    } else if (slip.x > 0) {
                        braking = 0;
                    }
                    squat = force.x;
                } else {
                    double pull = kEngine[who][level] * control.power * data.engine * friction * drive * helped;
                    double felt = 0;
                    if (!flies) {
                        felt = 0.25;
                        if (state == CarState::FromStop || state == CarState::FromCruise) felt = 1, pull += pull;
                    }
                    if (forward <= 0 && drive > 0.75) pull += pull;
                    force.x = pull - kDrag[level] * data.drag * slip.x;
                    squat = force.x * slip.x <= 0 ? 0.0 : force.x * felt;
                    if (slip.x >= 0 && drive > 0) braking = 0;
                }
                if (std::abs(squat) <= 16 && next != CarState::FromCruise && next != CarState::FromStop) squat = 0;
                if (hold(force.y, hover, slip.y, grip)) {
                    if (sliding > 0 && eighth) sliding--;
                } else {
                    noise.slips = true;
                    if (std::abs(slip.y) > 16) {
                        const size_t left = slip.y > 0 ? kLeft : 0;
                        slides[left] = slides[left + kFront] = true;
                    }
                    if (eighth) {
                        if (!sliding && s.player && touches) host.shake(pack, 0, 0.25f, later ? 0.125f : 0.25f, 2);
                        sliding++;
                    }
                }
            } else {
                const V3& w = frame->speed.angular;
                yawSpeed = w.z * n.z + w.y * n.y + n.x * w.x >= 0 ? 7 : -7;
                hold(force.y, hover, slip.y, f32(0.25 * grip));
                slides.fill(true);
                noise.spins = true;
            }

            // Its roof turns towards the ground's normal (0x1a1645)
            const V3 roofSeen = intoAxes(way, roof);
            V3 over;
            const f32 angle = turnBetween(roofSeen, {0, 0, 1}, over);
            double tilting = kTiltLoose[loose];
            if (flies && !(control.flags & CarControl::kHolds)) {
                if (slip.z > 8) {
                    if (s.player && std::abs(tilt) > 0.75) over.y = tilt * -2.0;
                    else tilting = 0;
                } else if (angle > 0.196349546313285828f && angle * kPi < angle * angle - (spin.x * over.x + over.z * spin.z + over.y * spin.y)) {
                    over = over * (1.0 - kTwoPi / angle);  // it goes on the long way round, if it already turns that way
                }
            }
            const double leaning = (flies ? 0.0 : 1.0) * kLean[level];
            torque.x = (roll.way * over.x - spin.x * roll.speed + 0.875f * data.lean * leaning * force.y) * tilting;
            torque.y = (pitch.way * over.y - pitch.speed * spin.y - squat * data.squat * 0.324999988079071045f * leaning) * tilting;
            torque.z = (yawSpeed - spin.z) * kYawLoose[loose] * yaw.speed;

            if (!(control.flags & CarControl::kDisableDriving)) {
                // The body's own weight still pulls: what the spring of the wheels gives comes on top of holding it
                const V3 weight = intoAxes(way, s.gravity);
                if (material != kNoMaterial) {
                    force.z = force.z - weight.z;
                    force.y = force.y - (1 < friction ? 1.0 : static_cast<double>(friction)) * weight.y;
                    if (force.z < -stick) force.z = -stick;
                } else if (touches) {
                    force = {};
                } else {
                    // In the air it falls faster, computer cars' help included
                    const double more = level == 2 && !loose ? 4.0 * sticks : 2.0 * sticks;
                    force = {weight.x * more, more * weight.y, more * weight.z};
                }
                const FrameData& whole = wholeBody(*frame);
                const V3 f = fromAxes(way, force), t = fromAxes(way, torque);
                const double mass = whole.bundledMass, inertia = whole.bundledInertia;
                const V3 total{mass * f.x, mass * f.y, mass * f.z};
                CarForce::add(*frame, {total, {inertia * t.x, inertia * t.y, inertia * t.z}}, ground, -16);

                // What it drives on is pushed the other way, but never faster than 32 (0x1a1a96)
                if (on && on->active) {
                    V3 arm = onPoint - on->pose.position;
                    V3 back = -total;
                    shortenArm(*on, arm);
                    const f32 size = std::sqrt(back.x * back.x + back.y * back.y + back.z * back.z);
                    if (size > 0) {
                        const double each = 1.0 / size;
                        const double gets = yieldAt(*on, {back.x * each, back.y * each, each * back.z}, arm) * size;
                        if (gets > 32) back = back * (32.0 / gets);
                        shortenArm(*on, arm);
                        Push::add(*on, {back, cross(arm, back)});
                    }
                }
            }
        }

        // Marks on the ground (0x1a1c04)
        if (control.flags & CarControl::kNoMarks || flies) {
            for (Wheel& w : wheels) w.mark = 0;
        } else {
            for (Wheel& w : wheels) w.mark = static_cast<uint8_t>(w.mark <= 4 ? 0 : w.mark - 4);
            for (size_t i = 0; i < wheels.size(); i++)
                if (slides[i] && wheels[i].material && !holds[i] && wheels[i].frame) wheels[i].mark = kMarkTicks;
        }
    }

    if (next != state) {
        host.changes(next);
        state = next;
    }
    if (s.stunts) {
        if (!stiff && s.seen) leanLater(s);
    } else if (!(control.flags & CarControl::kStiff)) {
        lean(shape, nod, s.difficulty);
    }
    noise.drive = drive;
    noise.silent = control.flags & CarControl::kSilent;
    if (flies) noise.slips = noise.spins = false;
    else if (state == CarState::Brake) noise.spins = true;
    forgetContacts();
    if (control.time && !(s.ticks & 7)) {
        control.passed++;
        if (!--control.time) set(CarControl::lasting(0, 2));
    }
    touches = false;
    if (s.stunts) {
        stunts.endStep(s.shoots);
        stunts.hit = !stunts.hit || sticks >= 2 ? 0 : static_cast<uint8_t>(stunts.hit - 1);  // HD 0x28cfbc
        stunts.lies = false;
    }
}

// 0x1a1e0c. All cars' bodies are of the form Curved along x; what the original has for Tube and the like no car asks for.
void Car::lean(std::array<V3, 3> by, double nod, uint8_t level) {
    SoftBodies& all = frame->pack->space->softBodies();
    if (!(all.shape(*frame)->rest.form == SoftForm{0, SoftForm::Curved})) return;
    SoftBody* body = all.bend(*frame);
    if (!body) return;
    if (body->priority <= 3) {
        body->priority = 3;
        body->setSpring(f32(kSoft[level] * data.softFrequency), data.softDamping);
    }
    V3 pushed = intoAxes(axesOf(frame->pose.turn), frame->joint->acceleration().linear);
    pushed = {0.03125 * pushed.x, 0.03125 * pushed.y, 0.03125 * pushed.z};
    limitLength(pushed, 6);
    const double much = nod * kLean[level];
    V3& middle = by[1];
    middle = {middle.x - pushed.x * much, middle.y - f32(much * pushed.y), middle.z - f32(much * pushed.z)};
    body->push(*body->bent(by, true), f32(body->spring.way / (kStepRate - body->spring.speed)));

    // Its front and back don't go into the ground
    if (!touches) return;
    const SoftPoints rest = body->rest(body->form());
    SoftPoints points = body->points(), speeds = body->speeds(body->form());
    bool changed = false;
    for (const size_t i : {0, 4, 1, 5}) {
        const V3& end = i & 1 ? by[2] : by[0];
        if (end.x * end.x + end.y * end.y + end.z * end.z != 0) continue;
        const double least = rest.at[i].z - 0.0625;
        if (!(least > points.at[i].z)) continue;
        points.at[i].z = least;
        if (speeds.at[i].z < 0) speeds.at[i].z = -speeds.at[i].z;
        changed = true;
    }
    if (!changed) return;
    body->setSpeeds(speeds);
    body->setPoints(points);
}

// PS2 0x1c0720, HD 0x2897e0. It bows only in its middle, away from what pushes it, and over a wheel that is pushed in farther than
// it can go. Its ends stand
void Car::leanLater(const CarStep& s) {
    SoftBodies& all = frame->pack->space->softBodies();
    if (!(all.shape(*frame)->rest.form == SoftForm{0, SoftForm::Curved})) return;
    SoftBody* body = all.bend(*frame);
    if (!body) return;
    if (body->priority <= 3) {
        body->priority = 3;
        body->setSpring(6, 0.375);
    }
    const Axes axes = axesOf(frame->pose.turn);
    const f32 length = body->shape->half.x;
    V3 pushed = intoAxes(axes, frame->joint->acceleration().linear) * (1.0 / 24);
    limitLength(pushed, 6);
    pushed = pushed * (data.leans * -0.09375 * length);
    if (s.beatPlays && s.beatPulse) {  // to the music, half of the time also from side to side or to and fro
        const double by = std::min(0.375, static_cast<double>(s.beatPulse) * s.beatStrength) / 12 * length;
        if (s.beatHalves >> 4 & 1) pushed[static_cast<int>(s.beatHalves >> 2 & 1)] += by * (s.beatHalves >> 1 & 1 ? 0.75 : -0.75);
        pushed.z -= by;
    }
    SoftPoints to = *body->bent({V3(), V3(pushed.x * 0.625, pushed.y * 0.75, pushed.z), V3()}, true);
    for (size_t i = 0; i < wheels.size() && !s.wheelsLocked; i++) {
        const Wheel& w = wheels[i];
        if (!w.frame || !w.material) continue;
        const f32 in = w.depth - 0.5, stands = in * 0.75;
        if (stands <= -0.0625) continue;
        const auto& ends = w.frame->body->ends[2];
        const double over = in - std::clamp<double>(stands, ends[0], ends[1]);
        V3 up = w.press;
        normalize(up);
        V3& corner = to.at[(i & kFront ? 4 : 0) + (i & kLeft ? 1 : 0)];
        corner += intoAxes(axes, up) * over;
        corner.y += over * (i & kLeft ? 0.5 : -0.5);
    }
    body->push(to, f32(body->spring.way / (s.time.rate - body->spring.speed)));
}

double yieldAt(const Frame& frame, const V3& way, const V3& arm) {
    const FrameData& body = *frame.body;
    if (jointOf(frame).kind() == JointKind::FreePoint) return 1.0 / body.bundledMass;
    const V3 t = cross(cross(arm, way), arm);
    return (t.z * way.z + t.y * way.y + t.x * way.x) / body.bundledInertia + 1.0 / body.bundledMass;
}

void CarForce::add(Frame& frame, const Motion& force, const V3& normal, double leastSpeed) {
    frame.touched = true;
    wakeUp(frame);
    std::unique_ptr<CarForce> out(new CarForce(frame, force));
    out->axes_[2] = normal;
    axesAboutZ(out->axes_);
    const FrameData& body = *frame.body;
    const double size = std::sqrt(body.inertia.x / body.mass) * 0.5;
    out->axes_[0] = out->axes_[0] * size;
    out->axes_[1] = out->axes_[1] * size;
    out->least_ = leastSpeed;
    out->gain_ = 3.0 * wholeBody(frame).bundledMass * 256.0 * 0.25;
    if (const auto island = islandFor(frame)) island->constraints.push_back(std::move(out));
}

void CarForce::addForces(const StepTime& time) {
    Node* node = frame_->node;
    if (!node) return;
    Motion& sum = node->force;
    sum.linear += force_.linear;
    sum.angular += force_.angular;
    // The later versions hold twice as hard, and while the solver looks along a straight line the same points press as before (PS2 0x16dc20, 0x16df30)
    const f32 gain = time.laterRules ? gain_ * 2.0 : static_cast<double>(gain_);
    const V3 &n = axes_[2], &v = frame_->speed.linear;
    const f32 straight = v.z * n.z + v.y * n.y + v.x * n.x;
    for (int i = 0; i < 4; i++) {
        V3 arm = axes_[i & 1];
        if (i & 2) arm = -arm;
        const V3 u = cross(frame_->speed.angular, arm);
        const double along = n.z * u.z + n.y * u.y + n.x * u.x + straight;
        bool& presses = presses_[static_cast<size_t>(i)];
        if (!time.laterRules || !time.straight) presses = along < least_;
        if (!presses) continue;
        const double push = (least_ - along) * gain;
        const V3 f = n * push;
        sum.linear += f;
        sum.angular += cross(arm, f);
    }
}

}  // namespace rerun::physics
