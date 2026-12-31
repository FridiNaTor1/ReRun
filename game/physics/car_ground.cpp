// How a car stands and drives in the later versions (HD 0x288b98 to 0x289070 and 0x28a100 to 0x28beec, the PS2's 0x1c0720 likewise). As on the Xbox it is one
// force for the whole body, but one speed after the other is put right: leaning, turning, up and down, ahead, to the side, each from what the last one left
#include <algorithm>
#include <cmath>

#include "physics/car.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"

namespace rerun::physics {
namespace {

// By difficulty, for computer cars and players alike
constexpr float kSteers[] = {0.0048828125f, 0.0078125f, 0.009765625f};  // HD 0x4416d4
constexpr float kFastest[] = {0.7f, 1.125f, 1.5f};                      // 0x4416e0
constexpr float kPulls[] = {1.5f, 3.0f, 3.0f};                          // 0x4416ec
constexpr float kRights[] = {5.0f, 4.0f, 4.0f};                         // 0x4416f8
constexpr float kSticks[] = {0.375f, 0.25f, 0.25f};                     // 0x441704

double mix(double from, double to, double part) { return from + (to - from) * part; }

// 0x3e8e64
double pull(double way, double speed, double frequency, double damping, const StepTime& time) {
    const SpringGains g = springGains(frequency, damping, time);
    return g.way * way - g.speed * speed;
}

}  // namespace

void Car::standsOn(const Contact& c, const V3& up) {
    if (!(c.depth > 0)) return;
    const Shape& shape = *c.form;
    const Pose& pose = frame->pose;
    f32 depth = c.depth, weight = c.depth;
    V3 n = c.normal;
    const f32 seen = rotateBack(pose.turn, n).z;
    if (seen < (n.z >= 0.5 ? -0.375 : 0.0)) {
        // Not under it, unless the car lies on its back: then from the other side
        if (!(seen < -0.75 && n.z < -0.5)) return;
        n = -n;
        depth = 0.53125, weight = weight * 0.125;
    }
    weight = weight * std::clamp(c.speed * 0.125 + 1.0, 0.125, 1.0);  // less where it is leaving
    const V3 middle = middleOf(shape);
    Wheel& w = wheels[static_cast<size_t>((middle.x > 0 ? kFront : 0) + (middle.y > 0 ? kLeft : 0))];
    Frame* on = c.other;
    const Frame* top = on;
    while (top->parent) top = top->parent;
    if (top->pack->still) on = nullptr;
    // The wheel's middle, brought onto the surface of what it stands on (PS2 0x1bf920)
    const V3 at = rotate(pose.turn, middle) + pose.position;
    const V3 arm = at + n * dot(c.otherPoint - at, n) - pose.position;
    if (on && !isFixed(*on)) n = (n + up) * 0.5;
    w.press = w.press + n * weight;
    w.arm = w.arm + arm * weight;
    w.weight = w.weight + weight;
    if (w.material && !(depth > w.depth)) return;
    w.edge = c.edge;  // HD 0x288ce4, 0x289054
    w.depth = depth;
    w.point = c.middle;
    w.on = on;
    w.material = static_cast<uint8_t>(c.otherMaterial + 1);
}

Car::Footing Car::footing() {
    Footing out;
    f32 all, deep, most;
    V3 middle;
    ground = {};
    for (Wheel& w : wheels) {
        if (!w.material) continue;
        out.face |= !w.edge;  // HD 0x28a160
        const f32 in = std::min(w.depth - 0.5, 0.25), root = in + 0.5, part = root * root;
        ground = ground + w.press;
        w.arm = w.arm * (1.0 / w.weight);
        middle = middle + w.arm * part;
        all = all + part;
        deep = deep + in * part;
        if (root > most) {
            most = root;
            out.under.linear = {};
            if (w.on && w.on->active && isFixed(*w.on)) out.under = {speedAt(*w.on, frame->pose.position), w.on->speed.angular};
        }
    }
    normalize(ground);
    out.normal = ground;
    if (all > 0) out.arm = middle * (1.0 / all), out.deep = deep / all;
    Q4 turn = frame->pose.turn;
    V3 over;
    if (turnBetween(axisZ(turn), ground, over) > 0) turn = multiply(turnFrom(over), turn);
    out.way = axesOf(turn);
    return out;
}

double Car::turnsPerWay(const CarStep& s, double drive, double brake, double sticks) const {
    const f32 speed = std::sqrt(squared(frame->speed.linear));
    const double fast = std::min(speed / 48.0, 1.0), slow = 1.0 - fast;
    return steer * (slow * slow + 2.0 * fast * slow * 0.375 + fast * fast * 0.125) * (1.0 - drive * 0.375 + brake) * kSteers[s.difficulty] * data.steering *
           (1.0 + tilt * 0.25) * std::min(sticks, 2.5);
}

// PS2 0x1c1338 to 0x1c17a0. Each wheel hangs on two springs: one brings its axle to where the car steers, away from what presses on
// it from the side and from the way it slips, the other its hub to the ground. The axle has the spin on it, so a fast wheel swings.
void Car::swingWheels(const CarStep& s, double turns) {
    springs = true;
    const Axes axes = axesOf(frame->pose.turn);
    const double length = frame->pack->space->softBodies().shape(*frame)->half.x;
    for (size_t i = 0; i < wheels.size(); i++) {
        Wheel& w = wheels[i];
        if (!w.frame) continue;
        w.hung = w.hangs;
        if (!s.wheelsLocked && !s.seen) {
            w.hangs = {}, w.swings = {};
            continue;
        }
        if (!s.wheelsLocked) {  // else it goes on as it was
            V3 aim(turns * (i & kFront ? -1.0 : 0.5) * length * 1.5, 1, 0);
            double spin, height = 0;
            const f32 in = w.depth - 0.5, stands = in * 0.75;
            if (!w.material || stands <= -0.0625) {
                normalize(aim);
                spin = dot(w.swings.angular, aim);
            } else {
                const V3 v = frame->speed.linear + cross(frame->speed.angular, w.arm);
                double along = dot(axes[0], v);
                if (w.on && w.on->active) along -= dot(axes[0], speedAt(*w.on, w.arm + frame->pose.position));
                spin = along * data.wheel[i & kFront];
                V3 up = w.press;
                normalize(up);
                const double side = dot(up, axes[1]);
                if (side * w.frame->body->rest.position.y < 0) aim.z -= side * 0.5;
                aim.z -= dot(axes[1], v) * 0.03125;
                aim.y = std::max(1.0, std::abs(static_cast<double>(aim.z)) * 2.0);
                normalize(aim);
                const auto& ends = w.frame->body->ends[2];
                height = std::clamp<double>(stands, ends[0], ends[1]);
            }
            V3 over;
            turnBetween(axisY(w.hangs.turn), aim, over);
            w.swings.angular += springPull(over, w.swings.angular - aim * spin, 8, 1) * s.time.seconds;
            w.swings.linear += springPull(V3(0, 0, height) - w.hangs.position, w.swings.linear, 6, 0.375) * s.time.seconds;
        }
        w.hangs.position += w.swings.linear * s.time.seconds;
        turnBy(w.hangs.turn, w.swings.angular * s.time.seconds);
    }
}

bool Car::hanging(const Frame& wheel, Pose& now, Pose& before) const {
    if (!springs) return false;
    for (const Wheel& w : wheels) {
        if (w.frame != &wheel) continue;
        const auto at = [&](const Pose& car, const Pose& way) {
            Pose out = multiply(car, wheel.body->fixedPlace ? wheel.body->rest : wheel.pack->place);
            out.position += rotate(out.turn, way.position);
            out.turn = multiply(out.turn, way.turn);
            return out;
        };
        now = at(frame->pose, w.hangs), before = at(frame->before, w.hung);
        return true;
    }
    return false;
}

void Car::drives(const CarStep& s, CarHost& host, const Footing& on, const Materials::Material& floor, double drive, double brake, double sticks, CarState next, std::array<bool, 4>& marks) {
    if (frame->priority || control.flags & CarControl::kDisableDriving) return;
    std::array<bool, 4> slides{};  // only slip from these forces draws a strip (0x28b804, 0x28bd40, 0x28bd98)
    const size_t level = s.difficulty;
    const double dt = s.time.seconds, rate = s.time.rate;
    const bool slide = next == CarState::Spinout, loose = control.flags & CarControl::kDisableStickiness || (!s.player && stunts.hit);
    const Axes& way = on.way;
    const FrameData& whole = wholeBody(*frame);
    const double mass = whole.bundledMass, inertia = whole.bundledInertia, share = mass / inertia;
    const Axes own = axesOf(frame->pose.turn);
    const V3& velocity = frame->speed.linear;
    const f32 speed = std::sqrt(squared(velocity)), forward = dot(own[0], velocity);

    const V3 linear = velocity - on.under.linear, angular = frame->speed.angular - on.under.angular;
    V3 slip = intoAxes(way, linear), spin = intoAxes(way, angular);
    const V3 roof = intoAxes(way, own[2]);
    const double steep = way[2].z, flat = std::max(std::min<double>(steep, roof.z), 0.0), up = std::max({steep, static_cast<double>(roof.z), 0.0});
    const double deep = std::min<double>(on.deep, 0.25);
    const bool barely = deep <= -1.0 / 6.0;

    // Their surfaces hold 1 or nothing, where most of the Xbox's hold 1.5 (materials.dat)
    const double friction = std::min<double>(s.materials->friction[0][floor.friction], 1.0);
    double grip = data.grip * friction * 32.0 * mix(0.25, 1, flat) * sticks * (loose ? 0.25 : 1.0);
    const double stick = flat * s.materials->stick[0][floor.stick] * sticks * kSticks[level] * (loose ? 0.125 : 1.0);

    // How fast it turns for each unit of speed: less the faster it is, more with the brake and the stick back
    const double turns = turnsPerWay(s, drive, brake, sticks);
    double ahead = forward;
    if (slide) {
        ahead = speed * 5.0;
        grip *= mix(0.5, 0.0625, std::min(std::abs(static_cast<double>(spin.z)) / 8.0, 1.0));
        if (thrust > 0.75) grip *= 0.5;
        slides.fill(true);
    }

    // Leaning towards the ground normal. HD 0x28b90c: a quarter when all the wheels in contact stand on edges.
    const double rights = kRights[level] * std::clamp(steep * 1.5, 0.125, 1.0) * (on.face ? 1.0 : 0.25) *
                          (barely ? 0.5 : 1.0) * (loose ? 0.375 : 1.0);
    const V3 over = cross(roof, V3(0, 0, 1)) * (1.625 - roof.z);
    spin.x = spin.x + pull(over.x, spin.x, rights, 0.75, s.time) * dt;
    spin.y = spin.y + pull(over.y, spin.y, rights, 0.75, s.time) * dt;
    spin.z = spin.z + (std::clamp(ahead * turns, -6.0, 6.0) - spin.z) * (20.0 * (loose ? 0.125 : 1.0) * (slide ? 0.25 : 1.0)) * dt;

    // Up and down, where it stands
    const V3 arm = intoAxes(way, on.arm), lifts = cross(arm, V3(0, 0, up));
    if (barely) grip *= 0.5;
    double load = pull(deep, slip.z + dot(lifts, spin), 8, 1, s.time) - s.gravity.z;
    if (load >= 0) {
        load /= squared(lifts) * share + 1.0;
        spin = spin + lifts * (share * load * dt);
    } else {
        load = std::max(pull(deep, slip.z, 8, 1, s.time) - s.gravity.z, -stick);
    }
    slip.z = slip.z + load * dt;

    // Ahead: the pedals pull less the nearer it is to its top speed, and nothing but the drag stops it without them
    const double turned = std::abs(static_cast<double>(steer)), height = std::max(arm.z * up, -1.0);
    const double side = grip * (1.5 - turned * 0.5) * (1.0 - std::abs(drive) * 0.375) * (1.0 - std::abs(brake) * 0.375);
    const double pedal = drive - (slide ? 0.0 : brake * (1.0 - turned * 0.75));
    double reached = 0;
    if (slip.x * pedal > 0) {
        const double top = data.topSpeed * std::min(sticks, 1.25) * control.power * kFastest[level] * (1.0 - tilt * 0.15);
        reached = std::min(std::abs(static_cast<double>(slip.x)) / top, 1.0);
    }
    const double push = pedal * std::clamp(load * 0.25, 0.0, 1.0) * mix(data.engine * kPulls[level], data.topSpeed * 0.25, reached) - slip.x * 0.25;
    slip.x = slip.x + push * dt;
    spin.y = spin.y + push * height * share * dt;
    if (std::abs(push) >= data.engine) slides[0] = slides[kLeft] = true;

    // To the side: all of it, as far as the tyres hold
    double hold = (spin.x * height - slip.y) * rate / (height * height * share + 1.0);
    if (std::abs(hold) > side) {
        const size_t left = hold < 0 ? kLeft : 0;
        slides[left] = slides[left + kFront] = true;
        noise.slips = true;
        hold = hold < 0 ? -side : side;
    }
    slip.y = slip.y + hold * dt;
    spin.x = spin.x - hold * dt * height * share;
    if (slide) noise.spins = true;

    const V3 change = fromAxes(way, slip) - linear, turn = fromAxes(way, spin) - angular;
    CarForce::add(*frame, {change * (rate * mass), turn * (rate * inertia)}, way[2], -16);

    for (size_t i = 0; i < wheels.size(); ++i) {
        if (!slides[i]) continue;
        marks[i] = true;
        const Wheel& w = wheels[i];
        if (!w.frame || !w.material || w.edge || w.on || (control.flags & CarControl::kNoMarks)) continue;
        V3 press = w.press;
        normalize(press);
        if (press.z <= 0.75) continue;  // 0x28bf40
        const V3 at = frame->pose.position + w.arm + press * (1.0 / 16);
        const V3 reach = at - frame->pose.position;
        const V3 acceleration = change * rate + cross(turn * rate, reach);
        V3 v = velocity + cross(frame->speed.angular, reach) + acceleration * dt;
        v = v - way[2] * dot(v, way[2]);
        V3 across = cross(on.normal, velocity + cross(frame->speed.angular, w.arm));
        normalize(across);
        host.skid(*w.frame, {at, across, v * dt, w.depth});
    }
}

}  // namespace rerun::physics
