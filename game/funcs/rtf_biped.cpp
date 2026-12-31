// The body of something that walks. All addresses are the PS2's (SLES_515.54); how it moves its limbs: parts/walk.cpp.
// Two things of the original's are left out because nothing that a computer drives gets there: the jump of a player's button with what
// holds it in the air (0x1bb8d0, 0x1bbf40), and a blow with a shape of type 5 (in 0x1ba7a0), whose time is never set.
#include <algorithm>
#include <cmath>
#include <limits>

#include "funcs/match_parts.h"
#include "funcs/planner.h"
#include "funcs/car.h"
#include "funcs/walker.h"
#include "physics/constraints.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "physics/stunt.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::Axes;
using physics::CarControl;
using physics::f32;
using physics::Q4;
using physics::V3;

namespace {
constexpr uint8_t kBody = 1, kBall = 3;  // Shape::type
}

void Walker::Shared::load(world::Fields& f) {
    topSpeed = f.number(0x34), turnRate = f.number(0x38), grip = f.number(0x44);
    nod = f.number(0x50), pitch = f.number(0x54), roll = f.number(0x58), twist = f.number(0x5c);
    headNod = f.number(0x64), headRoll = f.number(0x68), apart = f.number(0x6c);
    bounce = f.number(0x74), height = f.number(0x78), gives = f.number(0x7c), armsOut = f.number(0x80), elbows = f.number(0x8c);
    gaits = f.byte(0x95);
    cry = f.reference(0x98), steps = {f.reference(0x9c), f.reference(0xa0)};
}

Walker* walkerOf(const world::Pack& pack) {
    for (const world::Ref<world::Func>& func : pack.funcs)
        if (auto* walker = dynamic_cast<Walker*>(func.get())) return walker;
    return nullptr;
}

uint32_t Walker::turn() const { return world.ticks() + id * 4; }

Planner* Walker::driver() const {
    for (const world::Ref<world::Func>& func : pack()->funcs)
        if (func->sought == Sought::Planner && !func->switchedOff) return static_cast<Planner*>(func.get());
    return nullptr;
}

const world::Herded* Walker::herded() const {
    for (const auto* mover : {"jh_Sheep", "jh_PathFollower"})
        if (const auto* func = pack()->find(mover, false)) return dynamic_cast<const world::Herded*>(func);
    return nullptr;
}

const world::Pack* watches(const Planner& planner) {
    constexpr double kNear = 48;
    const physics::Pose& eyes = planner.frame->place();
    const auto* cues = planner.pack()->notes.find<world::DriverCues>();
    const std::array<std::pair<const world::Pack*, double>, 4> all{{{cues ? cues->who.get() : nullptr, 0.75},
                                                                    {planner.enemy.get(), 1.375 - planner.mood[0]},
                                                                    {planner.prize.get(), planner.enemyScore < planner.prizeScore ? 0.0625 : 8.0},
                                                                    {planner.hazard.get(), 0.25}}};
    const world::Pack* best = nullptr;
    double least = std::numeric_limits<float>::max();
    for (const auto& [one, weight] : all) {
        if (!one || !one->active) continue;
        const V3 way = pointBack(eyes, one->root().place().position);
        if (physics::squared(way) > kNear * kNear) continue;
        const double x = way.x * (way.x < 0 ? 32.0 : 0.125);  // what is behind it counts as far
        const double value = (x * x + way.y * way.y + way.z * way.z + 64.0) * weight * weight;
        if (value < least) least = value, best = one;
    }
    return best;
}

void Walker::runs(bool on) {
    if (!on) return;
    const physics::Pack& own = *pack()->body;
    const physics::Frame& root = own.root();
    if (world.setup.rules.overdrive()) physics::dropEnds(own.root()), pack()->setSignal(1, 1);  // PS2 0x1ba530
    // 0x1baa40: its ball reaches farther down than what is drawn of it; so far it sinks in
    f32 lowest;
    const bool led = herded();
    for (const uint32_t s : root.body->shapes) {
        const physics::Shape& shape = own.body->shapes[s];
        if (shape.type != kBall && !led) continue;
        for (const V3& p : shape.points) lowest = std::min<double>(lowest, p.z - shape.radius);
    }
    const physics::Box box = physics::pictureBox(*own.data, *root.data);
    f32& stands = nature().stands;
    stands = box.centre.z - box.half.z - lowest + 0.03125;
    if (stands <= 0.125 && !led) stands = 0.5;
    if (led) depth_ = -lowest;
    top_ = nature().topSpeed;
    foot_ = root.pose.position;
    control = {};
    state_ = State::Flies;
    material_ = 0, press_ = {}, on_ = {};
}

physics::Answer Walker::contact(const physics::Contact& c) {
    touched_ = true;
    const physics::Shape& shape = *c.form;
    if (shape.type == kBody) return physics::Answer::Ignore;
    if (shape.type != kBall) return physics::Answer::Go;
    if (c.otherForm->flags & physics::Shape::kPlain || c.otherForm->type == kBall || !(c.depth > 0)) return physics::Answer::Ignore;
    V3 n = c.normal;
    f32 depth = c.depth;
    if (n.z < 0.5) {
        if (n.z >= -0.875) return physics::Answer::Ignore;
        n = -n;  // it lies on its back
        depth = shape.radius;
    }
    physics::Frame* on = c.other;
    const physics::Frame* top = on;
    while (top->parent) top = top->parent;
    if (top->pack->still) on = nullptr;
    if (on && !physics::isFixed(*on)) n = (n + world.up()) * 0.5;
    press_ += n * c.depth;
    if (material_ && !(depth_ < c.depth)) return physics::Answer::Ignore;
    depth_ = depth;
    point_ = c.middle;
    on_ = on ? on->owner : nullptr;
    material_ = static_cast<uint8_t>(c.otherMaterial + 1);
    return physics::Answer::Ignore;
}

void Walker::takeOver(double seconds, uint8_t priority, uint8_t flags) {
    CarControl taken = CarControl::lasting(seconds, priority, world.setup.rules.overdrive());
    taken.flags = flags;
    if (taken.priority >= control.priority) control = taken;
}

void Walker::jump(const V3& way, double seconds, double keeps, bool rolls) {
    physics::Frame& root = *frame->body;
    if (root.priority) return;
    const V3 stood = ground;
    if (const CarControl thrown = physics::thrown(rolls, seconds); thrown.priority >= control.priority) control = thrown;
    physics::throwOver(root, stood, way, seconds, keeps, rolls, world.up(), world.gravity().z);
}

void throwOver(world::Pack& whom, const V3& way, double seconds, double keeps) {
    if (Car* car = carOf(whom)) car->throwOver(way, seconds, keeps, true);
    else if (Walker* walker = walkerOf(whom)) walker->jump(way, seconds, keeps, true);
    else physics::throwOver(*whom.root().body, {}, way, seconds, keeps, true, whom.world.up(), whom.world.gravity().z);
}

Walker::Pace Walker::push() {
    physics::Frame& root = *frame->body;
    const V3 at = root.pose.position;
    const bool stands = material_ != 0;
    physics::Frame* on = on_ ? on_->body : nullptr;
    physics::Motion under;
    ground = {};
    if (stands) {
        height_ = depth_ - nature().stands;
        ground = press_ * (depth_.value() / (std::sqrt(physics::squared(press_)) + 0.000244140625));
        physics::normalize(ground);
        if (on && on->active && physics::isFixed(*on)) {
            under = {physics::speedAt(*on, at), on->speed.angular};
            foot_ += physics::speedAt(*on, foot_) * static_cast<double>(world.stepLength());
        }
        if (control.flags & CarControl::kEndsOnGround && control.passed > 1) control = CarControl::lasting(0, 2);
    } else {
        height_ = 0;
    }

    Pace pace;
    const double fast = std::sqrt(physics::squared(root.speed.linear));
    State next = state_;
    if (!stands || control.flags & CarControl::kDisableDriving) {
        // It lies on its back
        if (!(control.flags & CarControl::kDisableFlightStabilizer) && touched_ && physics::axisZ(root.pose.turn).z < 0) jump({}, 0.75, 0.75, false);
        next = control.flags & CarControl::kHolds ? State::Walks : State::Flies;
    } else {
        // ---- Where it wants to go, and what it turns to (0x1bade0)
        const f32 ahead = thrust - reverse;
        const double wish = std::max(std::abs(ahead), std::abs(steer));
        V3 tilted;
        const double angle = physics::turnBetween(physics::axisZ(root.pose.turn), ground, tilted);
        const Q4 level = angle != 0 ? multiply(physics::turnFrom(tilted), root.pose.turn) : root.pose.turn;
        V3 way = rotate(level, {ahead, steer, 0});
        if (physics::squared(way) > 0.0009765625) physics::normalize(way);
        else way = {};
        V3 face = way;
        const Planner* const planner = driver();
        const world::Pack* const watched = planner ? watches(*planner) : nullptr;
        if (watched) {
            face = watched->middle() - pack()->middle();
        } else if (physics::squared(way) <= 0.0009765625) {
            V3 forward = rotateBack(level, physics::axisX(root.pose.turn));
            forward.z = 0;
            face = rotate(level, forward);
        }
        physics::normalize(face);

        // ---- The plane it stands on
        Axes plane;
        plane[2] = ground;
        plane[1] = physics::axisY(root.pose.turn);
        physics::straighten(plane, 2, 1);
        const double friction = world.materials.friction[0][world.materials.list.at(material_ - 1u).friction];
        const V3 to = intoAxes(plane, way), slip = intoAxes(plane, root.speed.linear - under.linear);
        const V3 spin = intoAxes(plane, root.speed.angular - under.angular);
        V3 look = intoAxes(plane, face);
        if (fast < 1.5) next = State::Stands;
        else if (state_ == State::Walks || fast > 2.0) next = State::Walks;
        else next = State::Stands;

        const physics::StepTime time{world.stepLength(), static_cast<float>(world::World::kStepsPerSecond)};
        const double most = friction * 2.0 * nature().grip, follows = std::min(most * 0.25, 20.0), pull = control.power * top_ * wish;
        V3 force{(to.x * pull - slip.x) * follows, (to.y * pull - slip.y) * follows, 0};
        if (const double size = force.x * force.x + force.y * force.y; size > most * most) force = force * (most / std::sqrt(size));

        V3 over;
        physics::turnBetween(intoAxes(plane, physics::axisZ(root.pose.turn)), {0, 0, 1}, over);
        look.x = look.x + slip.x, look.y = look.y + slip.y;
        if (look.x * look.x + look.y * look.y > 0.00390625) {
            const double front = look.x * 2.0;
            const double r = front < std::abs(look.y) ? (look.y >= 0 ? 1.0 : -1.0) : look.y / front;
            pace.look = r * 0.5;
            over.z = r * std::min(nature().turnRate * 0.25, 4.0);
        }
        const physics::SpringGains rights = physics::springGains(1.5, 0.75, time), hover = physics::springGains(3, 0.875, time);
        const V3 torque = over * rights.way - spin * rights.speed;

        const V3 weight = intoAxes(plane, world.gravity());
        force.x = force.x - weight.x * std::min(friction, 0.75);
        force.y = force.y - weight.y * std::min(friction, 1.0);
        force.z = height_ * hover.way - slip.z * hover.speed - weight.z;
        if (force.z < 0) force.z = 0;
        const V3 total = fromAxes(plane, force) * static_cast<double>(root.body->mass);
        physics::CarForce::add(root, {total, fromAxes(plane, torque) * static_cast<double>(root.body->inertia.x)}, ground, -16);

        // What it stands on is pushed the other way, but never faster than 32
        if (on && on->active) {
            V3 arm = point_ - on->pose.position, back = -total;
            physics::shortenArm(*on, arm);
            if (const double size = std::sqrt(physics::squared(back)); size > 0) {
                const double gets = physics::yieldAt(*on, back * (1.0 / size), arm) * size;
                if (gets > 32) back = back * (32.0 / gets);
                physics::Push::add(*on, {back, cross(arm, back)});
            }
        }
        pace.slip = slip;
    }
    state_ = next;
    return pace;
}

// Its limbs go with a body that somebody else moves
Walker::Pace Walker::led(const world::Herded& by) {
    const physics::Frame& root = *frame->body;
    Pace pace;
    height_ = 0;
    ground = {};
    if (!by.stands()) {
        state_ = State::Flies;
        return pace;
    }
    ground = by.ground();
    height_ = -nature().stands;
    material_ = 1;
    point_ = root.pose.position - ground * static_cast<double>(depth_);  // the ground under its middle
    Axes plane;
    plane[2] = ground;
    plane[1] = physics::axisY(root.pose.turn);
    physics::straighten(plane, 2, 1);
    pace.slip = intoAxes(plane, root.speed.linear);
    const double fast = std::sqrt(physics::squared(root.speed.linear));
    state_ = fast < 1.5 || (state_ != State::Walks && fast <= 2.0) ? State::Stands : State::Walks;
    const V3& to = pace.slip;
    if (to.x * to.x + to.y * to.y > 0.00390625) {
        const double front = to.x * 2.0;
        pace.look = (front < std::abs(to.y) ? (to.y >= 0 ? 1.0 : -1.0) : to.y / front) * 0.5;
    }
    return pace;
}

void Walker::step() {
    const world::Ref<world::Pack> keep = pack();
    const world::Herded* const by = herded();
    const Pace pace = by ? led(*by) : push();
    animate(pace, by);
    if (control.time && !(turn() & 7)) {
        control.passed++;
        if (!--control.time) control = CarControl::lasting(0, 2);
    }
    touched_ = false;
    material_ = 0, press_ = {}, on_ = {};
}

void Walker::state(world::StateHash& h) const {
    Func::state(h);
    for (const f32 v : {steer, thrust, reverse, tilt, control.power, phase_, height_, top_}) h.add(v);
    h.add(ground), h.add(foot_);
    for (const uint8_t v : {control.priority, control.time, control.passed, control.flags, static_cast<uint8_t>(state_), mood_, moodLasts_, leg_, since_}) h.add(v);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_biped, rerun::funcs::Walker::Shared, rerun::funcs::Walker);
}
