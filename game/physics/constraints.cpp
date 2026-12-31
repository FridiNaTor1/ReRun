#include "physics/constraints.h"

#include <algorithm>

#include "physics/soft_body.h"

namespace rerun::physics {
namespace {

// 0x2c94a4 to 0x2c94b0. The push over the speed is a line, then a parabola round the target, then even: it has no edge for Newton's method.
constexpr double kBend = 0.5, kStraight = -0.875, kRest = 0.3828125, kEven = 0.125, kLeastInverse = 6.103515625e-05;
constexpr size_t kMostPacks = 6;  // an island has fewer; one more, and the contact holds only one of the two (0x1d9b20)

const Frame& topOf(const Frame& frame) {
    const Frame* top = &frame;
    while (top->parent) top = top->parent;
    return *top;
}

void join(Island& island, const std::shared_ptr<Island>& self, Pack& pack) {  // 0x1d9980
    island.packs.push_back(&pack);
    pack.island = self;
}

std::shared_ptr<Island> with(Pack& pack) {
    if (!pack.island) {
        const auto made = std::make_shared<Island>();
        join(*made, made, pack);
    }
    return pack.island;
}

std::shared_ptr<Island> merge(Pack& a, Pack& b) {
    if (!a.island) {
        if (b.island) {
            join(*b.island, b.island, a);
            return b.island;
        }
        with(a);
    }
    const std::shared_ptr<Island> into = a.island, from = b.island;
    if (into == from) return into;
    if (!from) {
        join(*into, into, b);
        return into;
    }
    // 0x1d99f0. The list of constraints begins at the end of ours; the other's are put in front one by one
    while (!from->constraints.empty()) {
        into->constraints.push_back(std::move(from->constraints.back()));
        from->constraints.pop_back();
    }
    const std::vector<Pack*> packs = std::move(from->packs);
    from->packs.clear();
    for (Pack* pack : packs) join(*into, into, *pack);
    return into;
}

// The island for a constraint between two frames, or of one; null: neither can move (0x1d9b20)
std::shared_ptr<Island> islandOf(Frame* a, Frame* b) {
    for (;;) {
        Pack* one = a ? topOf(*a).pack : nullptr;
        Pack* two = b ? topOf(*b).pack : nullptr;
        if (one == two) two = nullptr;
        if (one && isFixed(*a)) one = nullptr;
        if (two && isFixed(*b)) two = nullptr;
        if (!one) one = two, two = nullptr;
        if (!one) return nullptr;
        if (!two) return with(*one);
        size_t packs = one->island ? one->island->packs.size() + 1 : 2;
        if (two->island) packs += two->island->packs.size() - 1;
        if (one->island == two->island || packs < kMostPacks) return merge(*one, *two);
        // Only one of them feels the other: rather the upper one, rather the light one
        const double lower = a->pose.position.z < b->pose.position.z ? 1 : 0;
        if ((lower + 2.0) * wholeBody(*a).bundledMass <= ((1.0 - lower) + 2.0) * wholeBody(*b).bundledMass) b = nullptr;
        else a = nullptr;
    }
}

bool passesOn(const Frame& frame) { return frame.parent && frame.body->flags & (FrameData::kLight | FrameData::kDriven); }

}  // namespace

std::shared_ptr<Island> islandFor(Frame& frame) { return islandOf(&frame, nullptr); }

bool isFixed(const Frame& frame) {
    for (const Frame* f = &frame; f; f = f->parent) {
        if (f->still) return true;
        if (!f->priority) return false;
    }
    return true;
}

const FrameData& wholeBody(const Frame& frame) { return *topOf(frame).body; }

V3 speedAt(const Frame& frame, const V3& point) {
    const V3 turning = cross(frame.speed.angular, point - frame.pose.position);
    return turning + frame.speed.linear;
}

void shortenArm(const Frame& frame, V3& r) {
    const double most = frame.body->inertia.x;
    const double lever = (r.x * r.x + r.y * r.y + r.z * r.z) * frame.body->mass * 0.875;
    if (!(lever > most)) return;
    r = r * std::sqrt(most / lever);
}

void ContactForce::add(Frame& one, Frame& two, std::span<const ContactPoint> points, const Axes& axes, double friction, bool fast, bool later) {
    Frame *a = &one, *b = &two;
    const V3 fromA = one.pose.position, fromB = two.pose.position;
    while (passesOn(*a)) a = a->parent;
    while (passesOn(*b)) b = b->parent;
    a->touched = b->touched = true;
    const std::shared_ptr<Island> island = islandOf(a, b);
    if (!island) return;

    std::unique_ptr<ContactForce> out(new ContactForce(*a, *b));
    const bool fixedA = isFixed(*a), fixedB = isFixed(*b);
    const FrameData &wholeA = wholeBody(*a), &wholeB = wholeBody(*b);
    const double massA = wholeA.bundledMass, massB = wholeB.bundledMass, inertiaA = wholeA.bundledInertia, inertiaB = wholeB.bundledInertia;
    const V3& n = axes[2];
    out->count_ = std::min(points.size(), kMost);
    out->later_ = later;
    out->axes_ = axes;
    for (size_t i = 0; i < out->count_; i++) {
        Point& p = out->points_[i];
        p.target = points[i].target;
        p.armA = later ? points[i].armA + (fromA - a->pose.position) : points[i].place - a->pose.position;
        p.armB = later ? points[i].armB + (fromB - b->pose.position) : points[i].place - b->pose.position;
        const auto shorten = [fast](const Frame& frame, V3& arm) {
            shortenArm(frame, arm);
            if (fast) arm = arm * 0.75;
        };
        if (!fixedA && !later) shorten(*a, p.armA);
        if (!fixedB && !later) shorten(*b, p.armB);
        // How easily the two give way there. The original asks for the first point's arms every time, so all points are equally stiff
        const Point& first = out->points_[later ? i : 0];  // PS2 0x16cb50: each its own
        const auto turning = [&n](const V3& arm, double inertia) {
            const V3 t = cross(cross(arm, n), arm);
            return (t.z * n.z + t.y * n.y + t.x * n.x) * 0.75 / inertia;
        };
        double yield;
        if (fixedB) yield = turning(first.armA, inertiaA) + 1.0 / massA;
        else if (fixedA) yield = turning(first.armB, inertiaB) + 1.0 / massB;
        else yield = turning(first.armB, inertiaB) + turning(first.armA, inertiaA) + 1.0 / massB + 1.0 / massA;
        // PS2 0x16cb50, 0x34e59c: twice as stiff, but shared among the points
        const double share = !later ? 1.0 : out->count_ == 1 ? 2.0 : out->count_ == 2 ? 1.25 : 1.0;
        const f32 strength = (fixedA || fixedB ? 768.0 : 256.0) * share;
        const double mass = yield <= kLeastInverse ? 16384.0 : 1.0 / yield;
        p.stiffness = strength * mass;
        p.rub = mass * 4.0 * friction;
    }
    out->twist_ = (fixedB ? inertiaA : fixedA ? inertiaB : inertiaB * inertiaA / (inertiaB + inertiaA)) * 0.0625;
    island->constraints.push_back(std::move(out));
}

// PS2 0x16d760, HD 0x224fa8: the same shape as the Xbox's, but steeper and even only just past the target
void ContactForce::addLater(const StepTime& time) {
    constexpr double kEnd = 0.9921875, kTop = 0.0078125;
    const Motion &a = a_->speed, &b = b_->speed;
    const V3 turn = intoAxes(axes_, a.angular - b.angular);
    const V3 torque = fromAxes(axes_, {turn.x * twist_, turn.y * twist_, turn.z * 4.0 * twist_});
    for (size_t i = 0; i < count_; i++) {
        Point& p = points_[i];
        const V3 slip = intoAxes(axes_, (a.linear + cross(a.angular, p.armA)) - (b.linear + cross(b.angular, p.armB)));
        const f32 u = slip.z - p.target;
        if (!time.straight) {
            if (u <= -kEnd) p.press = p.stiffness * -kEnd, p.slope = p.stiffness;
            else if (u >= kTop) p.press = p.stiffness * kTop, p.slope = 0;
            else p.press = 0, p.slope = (kTop - u + 1.0) * p.stiffness;
        }
        const V3 force = fromAxes(axes_, {slip.x * p.rub, slip.y * p.rub, p.press + f32(p.slope * u)});
        if (Node* node = a_->node) {
            node->force.linear -= force;
            node->force.angular -= cross(p.armA, force) + torque;
        }
        if (Node* node = b_->node) {
            node->force.linear += force;
            node->force.angular += cross(p.armB, force) + torque;
        }
    }
}

void ContactForce::addForces(const StepTime& time) {
    if (later_) return addLater(time);
    const auto moved = [](const Frame& frame) { return frame.node && frame.node->moved; };
    const bool anew = !known_ || moved(*a_) || moved(*b_);
    known_ = true;
    for (size_t i = 0; i < count_; i++) {
        Added& add = added_[i];
        if (anew) {
            const Point& p = points_[i];
            // 0x1b7f70: how a's point moves against b's, in the contact's axes
            const Motion &a = a_->speed, &b = b_->speed;
            const V3 speedA = cross(a.angular, p.armA) + a.linear, turningB = cross(b.angular, p.armB);
            const f32 speedBz = b.linear.z + turningB.z;
            const V3 against{speedA.x - (b.linear.x + turningB.x), speedA.y - (b.linear.y + turningB.y), speedA.z - speedBz};
            V3 slip = intoAxes(axes_, against);
            const V3 turn = intoAxes(axes_, a.angular - b.angular);
            slip.z -= p.target;

            const double u = slip.z;
            f32 press;
            if (u <= kStraight) {
                press = (u + kRest) * p.stiffness;
            } else if (u < kEven) {
                const double d = u - kStraight;
                press = (u - kBend * d * d + kRest) * p.stiffness;
            } else {
                press = ((kEven + kStraight) * 0.5 + kRest) * p.stiffness;
            }
            add.force = fromAxes(axes_, {slip.x * p.rub, slip.y * p.rub, press});
            const f32 spin = turn.z * 4.0;
            const V3 torque = fromAxes(axes_, {turn.x * twist_, turn.y * twist_, spin * twist_});
            const V3 leverA = cross(p.armA, add.force), leverB = cross(p.armB, add.force);
            add.turnA = {torque.x + leverA.x, torque.y + leverA.y}, add.turnAz = torque.z + leverA.z;
            add.turnB = {torque.x + leverB.x, torque.y + leverB.y}, add.turnBz = torque.z + leverB.z;
        }
        if (Node* node = a_->node) {
            node->force.linear -= add.force;
            V3& t = node->force.angular;
            t = {t.x - add.turnA[0], t.y - add.turnA[1], t.z - add.turnAz};
        }
        if (Node* node = b_->node) {
            node->force.linear += add.force;
            V3& t = node->force.angular;
            t = {add.turnB[0] + t.x, add.turnB[1] + t.y, add.turnBz + t.z};
        }
    }
}

void Push::add(Frame& at, const Motion& force) {
    if (!at.active || isFixed(at)) return;
    Frame* frame = &at;
    Motion f = force;
    while (passesOn(*frame)) {
        f.angular += cross(frame->pose.position - frame->parent->pose.position, f.linear);
        frame = frame->parent;
    }
    frame->touched = true;
    Pack& pack = *topOf(*frame).pack;
    pack.space->wake(pack);
    if (const auto island = islandFor(*frame)) island->constraints.push_back(std::unique_ptr<Constraint>(new Push(*frame, f)));
}

void Push::addForces(const StepTime&) {
    if (!frame_->node) return;
    frame_->node->force.linear += force_.linear;
    frame_->node->force.angular += force_.angular;
}

void Drag::add(Frame& frame, const Motion& speed, float rate) {
    if (!frame.active || isFixed(frame)) return;
    const FrameData& whole = wholeBody(frame);
    const f32 linear = whole.bundledMass * rate, angular = whole.bundledInertia * rate;
    frame.touched = true;
    Pack& pack = *topOf(frame).pack;
    pack.space->wake(pack);
    if (const auto island = islandFor(frame))
        island->constraints.push_back(std::make_unique<Drag>(frame, Motion{speed.linear * linear, speed.angular * angular}, linear, angular));
}

void Drag::addForces(const StepTime&) {
    if (!frame_->node) return;
    Motion& sum = frame_->node->force;
    const Motion& speed = frame_->speed;
    for (int i = 0; i < 3; i++) {
        sum.linear[i] -= linear_ * speed.linear[i];
        sum.angular[i] -= angular_ * speed.angular[i];
    }
    sum.linear += force_.linear;
    sum.angular += force_.angular;
}

// PS2 0x1a91f0. The force of its length is that at the start of the step, the way it goes during the step counts as speed.
// A rope pulls when its ends will be as far apart as it is long.
void SpringForce::addLater(const Spring& s) {
    constexpr double kStep = static_cast<double>(kStepSeconds), kPart = kStep * 0.75;
    const auto placeOn = [&](const Frame& frame, const V3& p) { return s.onBent ? softPoint(frame, p) : point(frame.pose, p); };
    const auto armOf = [&](const Frame& frame, const V3& p) {  // 0x1a90e0
        const V3 arm = p - frame.pose.position;
        return arm + cross(frame.speed.angular, arm) * kPart;
    };
    const V3 a = placeOn(*s.frame, s.place), b = s.other ? placeOn(*s.other, s.otherPlace) : s.otherPlace;
    // A light end is felt by what it hangs on, HD 0x278070, too. The bed of T. Wrecks' truck draws the truck forward by that
    Frame *one = s.frame, *other = s.other;
    while (passesOn(*one)) one = one->parent;
    while (other && passesOn(*other)) other = other->parent;
    std::unique_ptr<SpringForce> out(new SpringForce(*one, other));
    out->armA_ = armOf(*one, a);
    out->armB_ = other ? armOf(*other, b) : s.speed;
    const auto moved = [&](const Frame& frame, const V3& arm) { return frame.pose.position + arm + frame.speed.linear * kPart; };
    out->along_ = (other ? moved(*other, out->armB_) : b + s.speed * kStep) - moved(*one, out->armA_);
    const double length = static_cast<double>(s.length), far = std::sqrt(static_cast<double>(squared(out->along_)));
    out->taut_ = length > 0;
    if (out->taut_) {
        if (s.pulls && far < length) return;
        normalize(out->along_);
    }
    for (Frame* frame : {one, other}) {
        if (!frame) continue;
        frame->touched = true;
        Pack& pack = *topOf(*frame).pack;
        if (pack.space) pack.space->wake(pack);
    }
    out->rest_ = (b - a) * static_cast<double>(s.stiffness);
    if (const double way = std::sqrt(static_cast<double>(squared(b - a))); out->taut_ && way > 0) out->rest_ = out->rest_ * (1.0 - length / way);
    out->speed_ = static_cast<double>(s.damping) + s.stiffness * kStep;
    out->later_ = true;
    if (const auto island = islandOf(one, other)) island->constraints.push_back(std::move(out));
}

void SpringForce::add(const Spring& s) {
    if (s.later) return addLater(s);
    const auto placeOn = [&](Frame& frame, const V3& p) {
        frame.touched = true;
        Pack& pack = *topOf(frame).pack;
        if (pack.space) pack.space->wake(pack);
        return s.onBent ? softPoint(frame, p) : point(frame.pose, p);
    };
    std::unique_ptr<SpringForce> out(new SpringForce(*s.frame, s.other));
    out->way_ = s.stiffness, out->speed_ = s.damping;
    const double length = static_cast<double>(s.length);
    if (s.other) {
        const V3 a = placeOn(*s.frame, s.place), b = placeOn(*s.other, s.otherPlace);
        out->armA_ = a - s.frame->pose.position, out->armB_ = b - s.other->pose.position;
        if (length > 0.0) {
            V3 way = a - b;
            normalize(way);
            out->rest_ = way * length;
        }
    } else {
        const V3 a = placeOn(*s.frame, s.place);
        out->armA_ = a - s.frame->pose.position, out->armB_ = s.otherPlace;
        out->rest_ = s.speed * out->speed_;
        if (length > 0.0) {
            V3 way = a - s.otherPlace;
            normalize(way);
            const double by = static_cast<double>(s.stiffness) * length;
            V3& r = out->rest_;
            r = {way.x * by + r.x, f32(way.y * by) + r.y, f32(way.z * by) + r.z};
        }
    }
    if (const auto island = islandOf(s.frame, s.other)) island->constraints.push_back(std::move(out));
}

void SpringForce::addForces(const StepTime&) {
    const V3 &p = a_->pose.position, speedA = cross(a_->speed.angular, armA_) + a_->speed.linear;
    const double x = p.x + armA_.x, y = p.y + armA_.y;
    const f32 z = p.z + armA_.z;
    V3 force;
    if (later_) {  // PS2 0x1a9880
        V3 speed = (b_ ? cross(b_->speed.angular, armB_) + b_->speed.linear : armB_) - speedA;
        if (taut_) speed += (along_ * static_cast<double>(dot(speed, along_)) - speed) * 0.875;
        force = rest_ + speed * static_cast<double>(speed_);
    } else if (b_) {
        const V3 &q = b_->pose.position, speedB = cross(b_->speed.angular, armB_) + b_->speed.linear;
        const V3 off((q.x + armB_.x) - x, f32(q.y + armB_.y) - y, f32(q.z + armB_.z) - z);
        force = {f32((off.x + rest_.x) * way_) + f32((speedB.x - speedA.x) * speed_), (off.y + rest_.y) * way_ + (speedB.y - speedA.y) * speed_,
                 f32(f32(off.z + rest_.z) * way_) + f32(speedB.z - speedA.z) * speed_};
    } else {
        const V3 off(armB_.x - x, armB_.y - y, armB_.z - z);
        force = {f32(off.x * way_ + rest_.x) - speedA.x * speed_, off.y * way_ + rest_.y - speedA.y * speed_,
                 f32(f32(off.z * way_) + rest_.z) - f32(speedA.z * speed_)};
    }
    if (a_->node) a_->node->force.linear += force, a_->node->force.angular += cross(armA_, force);
    if (b_ && b_->node) b_->node->force.linear -= force, b_->node->force.angular -= cross(armB_, force);
}

void Island::forget(const Pack& pack) {
    std::erase_if(constraints, [&](const auto& c) { return c->acts(pack); });
    std::erase(packs, &pack);
}

Pack::~Pack() {
    if (space) space->ended(*this);
}

}  // namespace rerun::physics
