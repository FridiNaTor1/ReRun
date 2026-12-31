// How something that walks moves its limbs (rtf_biped, the second half of 0x1bb240 from 0x1bc408 on; all addresses are the PS2's). One foot stands still
// on the ground while the body goes on over it, and the other one swings; when the first is left too far behind they change places. Everything else
// follows from how far that step is: the chest rises, rolls and turns with it, the arms swing against the legs. On four legs the front ones are what the
// legs are here, and the hind legs mirror them. All goes to the joints as springs, so that a push shows.
// TNT Sheep also takes its gestures from the later table at 0x327820.
#include <algorithm>
#include <cmath>

#include "funcs/chance.h"
#include "funcs/moves.h"
#include "funcs/planner.h"
#include "funcs/walker.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/camera.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::JointKind;
using physics::Pose;
using physics::Q4;
using physics::V3;

namespace {

constexpr std::array<double, 2> kSides{-1, 1};  // 0x350788: the right one comes first
constexpr uint8_t kPriority = 4;
constexpr double kPi = 3.1415927f;

enum Tag : uint8_t { kHead = 3, kChest = 7, kHips = 11, kHindHips = 12, kRoot = 13 };  // FrameData::tag

double square(double x) { return x * x; }
// 0x3616b8 and after: a number for standing, one for half its pace and one for all of it
double byPace(double pace, double stands, double half, double full) {
    const double a = std::min(1.0, pace * 2.0), b = std::max(0.0, (pace - 0.5) * 2.0);
    return stands * (1.0 - a) + half * (a - b) + full * b;
}

// PS2 0x327820. Duration in beats, rest in groups of 32 simulation steps.
using Gesture = SheepGesture;
constexpr std::array<uint8_t, Gesture::Count> kDuration{15, 9, 7, 7, 7, 7, 3, 9, 3, 3, 1, 3, 9, 9, 9, 9, 7, 7, 3, 9, 6, 7, 9, 12};
constexpr std::array<uint8_t, Gesture::Count> kRest{16, 12, 1, 1, 1, 1, 2, 2, 6, 6, 12, 8, 12, 12, 12, 12, 12, 12, 32, 16, 16, 16, 48, 48};

// 0x1e9400. The car-only actions have zero weight, but they still take a draw.
void chooseGesture(Gesture& g, Planner& planner, const world::Pack* watched, const world::DriverCues& cues, bool flies, uint8_t beat, bool tick) {
    using C = world::DriverCues;
    using enum SheepGesture::Action;
    const bool changed = beat != g.beat;
    g.beat = beat;
    if (changed && g.left && !--g.left) g.rest[g.action] = kRest[g.action];
    if (tick)
        for (auto& n : g.rest)
            if (n) --n;
    const auto bits = cues.bits;
    if (!bits && !(changed && !g.left)) return;
    const auto [angry, scared, excited, happy] = planner.mood;
    const auto has = [bits](uint32_t any) { return (bits & any) != 0; };
    const auto hurts = bits & C::kHurt, hurt = (bits & C::kHasHurt) >> 2, pleased = (bits & C::kPleased) >> C::kPleasedShift;
    const bool help = has(C::kHelpless), danger = has(C::kThreatened);
    const auto* foe = g.who && g.who->driven ? g.who.get() : planner.enemy.get();
    const bool near = foe && foe->driven && squared(foe->root().place().position - planner.frame->place().position) < 4096;
    const double interest = hurts + hurt + has(C::kMet) + has(C::kWasPassed) + has(C::kHasPassed);
    const auto weight = [&](Gesture::Action a) -> double {
        const bool same = a == g.action;
        switch (a) {
            case Wave: return near ? (static_cast<double>(happy) + has(C::kHasPassed) + has(C::kWasPassed) + hurt - scared * 0.25) * 0.375 : 0;
            case Hazard: return watched == planner.hazard.get() ? excited + 3.0 + scared : 0;
            case Pickup: return watched == planner.prize.get() ? (happy + 1.0) * 0.375 : 0;
            case Point: return watched ? (angry + interest) * 0.375 : 0;
            case Look: return watched ? interest * 0.375 : 0;
            case Flap: return (happy + excited) * 0.5 + (flies ? 3 : -1) - scared;
            case Fist: return near ? static_cast<double>(angry) + 2 * has(C::kMet) + same + 2 * hurts : 0;
            case Hands: return has(C::kHitHard | C::kBrokeSomething | C::kMet) || danger || same ? (scared + 1.0) * 0.5 : 0;
            case Raise:
                return (flies && has(C::kStateChanged)) || has(C::kHitHard | C::kBrokeSomething | C::kMet) || danger || same ? excited * 0.5 + 1.5 + danger * 2 : 0;
            case OneArm: return flies || has(C::kBrokeSomething) || danger || same ? (happy + excited) * 0.5 + 1.5 - scared : 0;
            case Cheer:
            case CheerUp:
            case CheerBack:
                if (hurt < 2 && !has(C::kTookFlag) && !pleased && !same) return 0;
                return (a == CheerUp ? (angry + excited) * 0.5 : happy) + (a == Cheer ? 0.75 : 1.25) + 2 * same;
            case Dance:
            case DanceUp:
            case DanceAcross: return hurt >= 2 || pleased >= 2 || same ? happy + angry + 2.0 + 2 * same : 0;
            case Stunned: return has(C::kHurt | C::kHurtByNobody) || same ? 2 : 0;
            case Fail:
            case FailAgain: return (a == Fail && hurts) || has(C::kHurtByNobody | C::kFellBack) || help || same ? 2 + 2 * help + 2 * same : 0;
            default: return a == Bored || a == BoredAgain ? 0.0625 - excited : 0;
        }
    };
    auto& random = planner.world.gestures();
    float best = static_cast<float>(part(random));
    auto chosen = None;
    for (uint8_t i = 0; i < Count; i++) {
        if (g.rest[i]) continue;
        const auto a = static_cast<Gesture::Action>(i);
        const float odds = static_cast<float>(weight(a)) * (static_cast<float>(part(random)) + (g.action == a ? 0.5f : 0.0f));
        if (odds > best) best = odds, chosen = a;
        else if (a == g.action && chosen == None && odds > 0) chosen = a;
    }
    if (chosen == g.action && g.left) return;
    g.rest[g.action] = kRest[g.action];
    if (cues.who || chosen == None) g.who = cues.who.get();
    g.action = chosen;
    g.left = kDuration[chosen];
}

// Through a step: from the first to the last, drawn to the middle one
double through(double t, double from, double middle, double to) { return from * square(1.0 - t) + middle * 2.0 * t * (1.0 - t) + to * square(t); }

// ---- Springs (0x1e4c50, 0x1e4d40, 0x1e4ee0)

struct Spring {
    float frequency = 6, damping = 0.5;
};
void turnTo(const physics::Frame& frame, const Q4& to, const Spring& s) {
    if (frame.joint && physics::jointOf(frame).kind() == JointKind::Ball) physics::jointOf(frame).springTo({{}, to}, true, false, s.frequency, s.damping, kPriority);
}
void bendTo(const physics::Frame& frame, double angle, const Spring& s) {
    if (physics::jointOf(frame).kind() == JointKind::Hinge) {
        physics::JointMemory m{};
        physics::jointOf(frame).remember(m);
        const physics::SpringGains g = physics::springGains(s.frequency, s.damping, {physics::kStepSeconds, physics::kStepRate});
        const f32 a = (angle - m[0]) * g.way - m[1] * g.speed;
        frame.joint->push(&a, kPriority);
    } else {
        Q4 to;
        turnAbout(to, 2, angle);
        turnTo(frame, to, s);
    }
}

Q4 unit(const V3& turn, double w = 1) {  // 0x1f3960
    const double by = 1.0 / std::sqrt(w * w + physics::squared(turn));
    return {w * by, turn.x * by, turn.y * by, turn.z * by};
}
// The sum of a turn's parts, never more than some 67 degrees (0x1e5b20)
Q4 turnOfParts(const V3& turn) {
    const double much = physics::squared(turn);
    return unit(turn, much > 2.25 ? std::sqrt(much) * 1.5 : 1.0);
}
Q4 headOf(const V3& turn) { return {1, turn.x, turn.y, turn.z}; }  // its length counts only later
// 0x1f2b80: z there, and y as near to that way as it goes
Q4 bringZThenY(const V3& z, const V3& y) {
    Q4 q = physics::bringZ(z);
    const V3 v = rotateBack(q, y);
    turnAbout(q, 2, physics::arcTangent(-v.x, v.y));
    return q;
}
// Of a bone's two ends from each other: how far the joint between two bones is bent (0x1e5b20, 0x1e50f0)
double between(double a, double b, double far2) { return (a * a + b * b - far2) / (a * b * 2.0); }

}  // namespace

// 0x1e3aa0: which frame is what
struct Walker::Limbs {
    struct Limb {
        const physics::Frame *upper = nullptr, *lower = nullptr, *end = nullptr;
        V3 at;  // of the upper one in the root, at rest
    };
    const physics::Frame *root, *chest = nullptr, *head = nullptr, *hips = nullptr, *hindHips = nullptr;
    V3 chestAt;
    std::array<Limb, 2> arms, legs;  // on four legs `arms` are the hind legs
    f32 arm, upperArm, lowerArm, leg, thigh, shin;
    bool four = false;
    physics::Axes axes;

    explicit Limbs(const physics::Frame& body) : root(&body), axes(physics::axesOf(body.pose.turn)) {
        if (body.children.empty()) return;
        const auto tagged = [](const physics::Frame* f, uint8_t tag) { return f->body->tag == tag; };
        const auto deeper = [&](const physics::Frame*& f, uint8_t tag) {
            while (!f->children.empty() && tagged(f->children[0], tag)) f = f->children[0];
        };
        const physics::Frame* first = body.children[0];
        const auto& all = first->children;
        std::array<const physics::Frame*, 2> l{}, a{};
        if (all.size() >= 2 && tagged(all[1], kHips)) {
            hips = all[1], four = true;
            if (hips->children.size() < 3) return;
            hindHips = hips->children[2];
            if (hindHips->children.size() < 2) return;
            a = {hindHips->children[0], hindHips->children[1]};
        } else if (all.size() >= 4 && tagged(all[3], kHips)) {
            hips = all[3];
            if (hips->children.size() < 2) return;
        } else if (all.size() < 5) {
            return;
        }
        l = hips ? std::array<const physics::Frame*, 2>{hips->children[0], hips->children[1]} : std::array<const physics::Frame*, 2>{all[3], all[4]};
        chest = first;
        deeper(chest, kChest);
        if (chest->children.size() < (four ? 1u : 3u)) {
            chest = nullptr;
            return;
        }
        head = chest->children[four ? 0 : 2];
        deeper(head, kHead);
        if (!four) a = {chest->children[0], chest->children[1]};
        for (size_t i = 0; i < 2; i++) {
            if (a[i]->children.empty() || l[i]->children.empty()) {
                chest = nullptr;
                return;
            }
            arms[i] = limb(a[i]), legs[i] = limb(l[i]);
        }
        chestAt = restIn(*chest);

        // A runner can carry its skeleton in a separate pack. Each frame's
        // object number and vertices are local to the pack that owns it.
        const physics::Box box = physics::pictureBox(*first->pack->data, *first->data);
        leg = legs[0].at.z - (box.centre.z - box.half.z);
        thigh = -(legs[0].upper->body->jointOffset.z + legs[0].lower->body->rest.position.z);
        shin = leg - thigh;
        if (four) {
            arm = leg, upperArm = thigh, lowerArm = shin;
        } else {
            const physics::Frame& lower = *arms[0].lower;
            upperArm = lower.body->rest.position.x + arms[0].upper->body->jointOffset.x;
            if (arms[0].end) lowerArm = -arms[0].end->body->rest.position.y - lower.body->jointOffset.y;
            else lowerArm = std::sqrt(physics::squared(physics::pictureBox(*lower.pack->data, *lower.data).half));
            arm = upperArm + lowerArm;
        }
    }
    explicit operator bool() const { return chest != nullptr; }

    static V3 restIn(const physics::Frame& frame) {
        Pose at = frame.body->rest;
        for (const physics::Frame* f = frame.parent; f && f->parent; f = f->parent) at = multiply(f->body->rest, at);
        return at.position;
    }
    static Limb limb(const physics::Frame* upper) {
        const physics::Frame* lower = upper->children[0];
        return {upper, lower, lower->children.empty() ? nullptr : lower->children[0], restIn(*upper)};
    }
    // 0x1e4690: a place in the world from where that leg's foot is at rest, in lengths of the leg
    V3 footAt(size_t which, const V3& place) const {
        const V3 p = pointBack(root->pose, place), lower = restIn(*legs[which].lower);
        const double by = 1.0 / leg;
        return {(p.x - lower.x) * by, (p.y - lower.y) * by, (p.z - legs[which].at.z) * by};
    }
    V3 footOf(size_t which) const {  // 0x1e4820
        const physics::Frame& lower = *legs[which].lower;
        const V3& off = lower.body->jointOffset;
        return point(lower.pose, {-off.x, shin - off.y, -off.z});
    }

    struct Goal {
        V3 bodyPlace, bodyTurn, headTurn;  // the last two as the parts x, y, z of a turn whose w is 1
        bool looks = false;
        Q4 head;                           // when it does
        std::array<V3, 2> feet;            // in lengths of the leg, from their hips
        std::array<V3, 2> hands;           // only a way
        std::array<f32, 2> elbows;
    };
    void push(const Goal& goal, double height) const;

private:
    void pushHead(const Q4& body, Q4 to) const;
    void pushArm(size_t which, const Goal& goal, const Q4& body) const;
    void pushLeg(size_t which, const V3& foot, const Pose& on, double height) const;
};

// ---- What it feels and how it walks then

void Walker::moods(Planner& planner) {
    const auto state = state_ == State::Flies ? physics::CarState::Flight : physics::CarState::Rest;
    planner.laterMood(pack()->notes.get<world::DriverCues>().bits, !(turn() & 0x7f), thrust + reverse, state, mood_, moodLasts_);
}

Walker::Gait Walker::gait() const {
    constexpr std::array kByMood{Gait::Plain, Gait::Creeps, Gait::Stamps, Gait::Skips, Gait::Flees, Gait::Droops};
    const Planner* const planner = driver();
    auto gait = static_cast<uint8_t>(kByMood[mood_]);
    if (!mood_ && planner) gait = static_cast<uint8_t>(planner->mood[2] < 0.25f ? Gait::Bored : planner->mood[2] >= 0.9f ? Gait::Hurries : Gait::Plain);
    const uint8_t may = nature().gaits;
    if (!(may >> gait & 1))
        for (uint8_t i = 0; i < 8; i++)
            if (may >> i & 1) return static_cast<Gait>(i);
    return static_cast<Gait>(gait);
}

// ---- A step

void Walker::animate(const Pace& going, bool led) {
    using world::DriverCues;
    const world::Ref<world::Pack> own = pack();
    Planner* const planner = driver();
    if (!planner && !led) return;
    const bool bomber = planner && world.setup.rules.overdrive() && own->find("dp_torpedo", false);
    if (!bomber && !own->isRoot()) return;
    if (bomber && !own->notes.find<SheepGesture>()) planner->mood[2] = 0.5f;
    const physics::Frame& root = *frame->body;
    const Limbs limbs(root);
    if (!limbs) return;
    DriverCues& cues = own->notes.get<DriverCues>();
    const world::Pack* const watched = planner ? watches(*planner) : nullptr;
    const Shared& n = nature();
    if (cues.bits & (DriverCues::kThreatened | DriverCues::kHurt | DriverCues::kHurtByNobody))
        if (const auto* cry = static_cast<const world::Resource*>(n.cry.get())) world.hear(*this, {&cry->data, root.pose.position, {}});

    const double slip = std::sqrt(going.slip.x * going.slip.x + going.slip.y * going.slip.y), top = top_, rate = slip / top;
    const double pace = std::min(rate, 1.0), half = top * 0.5, runs = slip > half ? std::min(slip / half - 1.0, 1.0) : 0.0;
    const double ahead = static_cast<double>(world.beat.count()) + 0.35f;
    const bool pulse = world.setup.rules.overdrive() ? world.beat.pulse() : world.beat.playing() && ahead - std::floor(ahead) < 4.0 / 30 * world.beat.perSecond();

    f32 nod = n.nod, lean = n.pitch + 0.125 * pace, headLean = n.pitch, roll = n.roll, twist = n.twist, headNod = n.headNod, headRoll = n.headRoll;
    f32 bounce = n.bounce, height = n.height, gives = n.gives, armsOut = n.armsOut, headTwist = 0.125;
    f32 elbow = n.elbows * byPace(pace, 0.5, 1, 2), armsFront = byPace(pace, 0, 0, 0.25);
    switch (gait()) {
        case Gait::Plain:
        case Gait::Bored:
        case Gait::Hurries: break;
        case Gait::Skips:
            if (slip <= top * 0.2f || slip >= top * 0.625) break;
            headTwist = 1, height = height - 0.0625, headLean = -0.25;
            nod = nod * 1.5, bounce = bounce * 1.25, elbow = elbow * 1.5, twist = twist * 1.25, armsOut = armsOut * 2.0;
            break;
        case Gait::Droops:
            if (slip >= top * 0.25) break;
            headLean = 0.375, elbow = elbow * 0.125, headRoll = headRoll * 1.5, height = height - 0.125, roll = roll * 1.5;
            break;
        case Gait::Stamps:
            if (slip <= top * 0.75) break;
            headTwist = 1, elbow = elbow * 0.125, nod = nod * 1.5, headLean = -0.25;
            height = height - 0.125, bounce = bounce * 1.5, twist = twist * 1.25, gives = gives * 1.25;
            break;
        case Gait::Creeps:
            if (slip <= top * 0.75) break;
            headTwist = 0, armsFront = 0.5, height = height - 0.125, armsOut = armsOut + 0.5, lean = 0.25;
            nod = nod * 0.5, headNod = headNod * 0.5, twist = twist * 0.5, headRoll = headRoll * 0.5;
            break;
        case Gait::Flees:
            if (slip > top * 0.75) headTwist = 0.5, lean = -0.125, headLean = -0.325f;
            break;
    }

    // ---- How far the step is: -1 to 1
    V3 way = going.slip;
    way.z = 0;
    if (slip * slip <= 0.015625) way = {1, 0, 0};
    else physics::normalizeFlat(way);
    V3 behind = limbs.footAt(leg_, foot_);
    const double stride = std::max(rate * 1.5, 0.125);
    f32 done = -(way.x * behind.x + way.y * 2.0 * behind.y) / std::max(stride, 0.25);
    since_ = static_cast<uint8_t>(since_ + 1);
    const double most = pulse ? 0.5 : 1.25;  // the feet keep to the music
    if ((most <= done || done <= most * -1.5) && since_ > 4) {
        leg_ ^= 1;
        since_ = 0;
        foot_ = limbs.footOf(leg_) + root.speed.linear * 0.125;
        if (material_) {
            foot_ += ground * dot(point_ - foot_, ground);
            if (const auto* sound = static_cast<const world::Resource*>(n.steps[world.gestures().next() & 1 ? 0 : 1].get())) {
                world::Heard h{&sound->data, foot_, {}};
                h.part = 0.5f;
                world.hear(*this, h);
            }
        }
        behind = limbs.footAt(leg_, foot_);
        done = -behind.x * 16.0;
    }
    const double t = (std::clamp<double>(done, -1, 1) + 1.0) * 0.5;
    phase_ = (t + leg_) * 0.5;
    const size_t stands = leg_, swings = leg_ ^ 1u;

    // ---- What pushes it
    const physics::Motion pushed = limbs.chest->joint->acceleration();
    V3 give = intoAxes(limbs.axes, pushed.linear) * (1.0 / top * 0.375 * gives);
    const V3 turned = intoAxes(limbs.axes, pushed.angular);
    physics::limitLength(give, 0.75);
    const V3 up{limbs.axes[0].z, limbs.axes[1].z, limbs.axes[2].z};

    // ---- The body goes with the step
    const double u = 1.0 - t, even = through(t, 1, 1, -1);
    const f32 sway = kSides[stands] * (even + runs * (u * u * u + u * u * t * 3.0 - u * t * t * 3.0 - t * t * t - even));
    const f32 beat = pulse ? world.beat.strength() * -0.175f : 0.0f;
    const f32 rolls = sway * byPace(pace, 0, 0.5, 0.5) + beat, twists = rolls * twist;
    const f32 jumps = byPace(pace, beat, through(t, 1, 1, -1) * 0.125, byPace(t, 0.25, -0.375, 0.25));
    const f32 nods = jumps * -1.5 * nod;
    Limbs::Goal goal;
    goal.bodyPlace = {limbs.leg * jumps * gives * -0.25, limbs.leg * rolls * roll * 0.03125, limbs.leg * (height + jumps * bounce * 0.5)};
    goal.bodyTurn = V3{rolls * roll * 0.25 - (up.y + give.y * 0.5), nods + lean + up.x + give.x, twists} * 0.5;
    goal.headTurn = V3{rolls * headRoll * -0.125 - (give.y * 0.75 + up.y * 1.5), headLean - nods * headNod + up.x * 1.5 - give.x * 0.5,
                       going.look + twists * headTwist} * 0.5;

    // Now and then it looks at somebody (0x1e6700)
    const auto beats = static_cast<uint32_t>(static_cast<int32_t>(static_cast<double>(world.beat.count()) + 0.85f)) & 0xff;
    const auto face = [&](const world::Pack* atPack, double leanBy) {
        V3 at;
        if (!atPack || !(beats >> 1 & 3)) {  // 0x1e65e0: or right into the picture
            const world::Camera* camera = cues.who ? world.cameraOf(cues.who.get()) : nullptr;
            if (!camera && planner && planner->enemy) camera = world.cameraOf(planner->enemy.get());
            if (!camera) camera = world::nearestCamera(world, limbs.head->pose.position);
            at = camera ? camera->place.position : limbs.chest->pose.position + limbs.axes[0] * 8.0 + V3(0, 0, 4);
        } else {
            const Planner* const its = plannerOf(*const_cast<world::Pack*>(atPack));
            at = its ? its->worldPoint() : atPack->middle();
        }
        V3 there = intoAxes(limbs.axes, at - limbs.head->pose.position);
        if (there.z < 0.125) there.z = 0.125;
        const V3 roof = axisZ(goal.looks ? goal.head : headOf(goal.headTurn)) + V3(0, 0, 1);
        goal.looks = true;
        goal.head = physics::bringX(there);
        rollUp(goal.head, roof);
        const V3 x = axisX(goal.head);
        const double side = 0.125 * leanBy, front = 0.25 * leanBy;
        goal.bodyTurn += V3{x.y * -side, x.x * side - x.z * front, x.y * front};
    };
    if (watched) {
        const uint32_t each = planner->mood[0] >= 0.5f || planner->mood[1] >= 0.625f ? 2 : 4, bar = planner->mood[1] < 0.25f ? beats >> 1 : beats;
        if (((bar * 0x343fdu + 0x269ec3u) >> 16) % each == 0) face(watched, 0.25);
    }

    // ---- Feet
    const double lift = byPace(pace, -0.875, -0.75, -0.25), lands = byPace(pace, -0.875, -0.875, -0.5), forth = byPace(pace, 0, 0, -0.125);
    const double far = std::min(stride, 0.875), apart = std::max(0.0, 1.0 - n.apart * 0.5) * 0.125, wide = n.apart * 0.0625;
    if (behind.x > -1) goal.feet[stands] = {behind.x, behind.y, -1};
    else goal.feet[stands] = {forth - far, -(apart - wide) * kSides[stands], lift};
    const double x = forth - far + t * far * 2.0, y = kSides[stands] * (through(t, apart, -apart, apart) - wide);
    goal.feet[swings] = {x * way.x - y * way.y, y * way.x + x * way.y, lift + t * (lands - lift)};
    if (!material_) goal.feet[swings] -= give;

    // ---- Hands
    const double low = byPace(pace, elbow, elbow * 2.0, elbow * 2.0), high = byPace(pace, elbow, elbow * 8.0, elbow * 8.0);
    const double hangs = byPace(pace, -1.1f, -1.1f, -0.95f), raised = byPace(pace, -1.1f, -0.8f, -0.7f);
    for (size_t i = 0; i < 2; i++) {
        const double s = (1.0 - sway * kSides[i]) * 0.5;
        goal.elbows[i] = std::clamp(through(s, low, i == stands ? high : low, high), 0.0, 2.0);
        const V3 hand{armsFront - goal.feet[i].x * 0.5, goal.feet[i].y * 0.5 + armsOut * kSides[i],
                      armsOut * 2.0 + through(s, hangs, i == stands ? raised : hangs, raised)};
        goal.hands[i] = hand - give - cross(turned, limbs.arms[i].upper->body->rest.position);
    }

    if (planner) moods(*planner);
    // 0x1e5b20 skips arm springs for the four-legged rig. Its head and chest still take the gesture.
    if (bomber) {
        using enum SheepGesture::Action;
        auto& g = own->notes.get<SheepGesture>();
        chooseGesture(g, *planner, watched, cues, state_ == State::Flies, static_cast<uint8_t>(beats), !(turn() & 0x7f));
        const auto turnHead = [&](int axis, double angle) {
            if (!goal.looks) goal.head = headOf(goal.headTurn), goal.looks = true;
            turnAbout(goal.head, axis, angle);
        };
        const double progress = 1.0 - static_cast<double>(g.left) / kDuration[g.action];
        const auto* foe = g.who && g.who->driven ? g.who.get() : planner->enemy.get();
        switch (g.action) {
            case Wave:
            case Fist:
                if (foe && foe->driven) face(foe, g.action == Wave ? 0 : 0.25);
                break;
            case Hazard:
            case Pickup:
            case Point:
            case Look:
                if (watched) face(watched, 0);
                break;
            case Raise:
                if (!g.who || !(beats >> 1 & 3)) turnHead(1, -1);
                else face(g.who.get(), 0.25);
                break;
            case Cheer:
                face(nullptr, 1);
                turnHead(1, (pulse ? 0.5 : 0.0) - 0.17);
                if (pulse) goal.bodyTurn.y -= 0.1875;
                break;
            case CheerUp:
                if (pulse) turnHead(1, -0.375);
                break;
            case CheerBack:
                goal.head = {}, goal.looks = true;
                turnHead(1, pulse ? -0.75 : -0.5);
                break;
            case Dance: {
                const double swayTo = kSides[beats >> 1 & 1] * (pulse ? 0.125 : 0.0625);
                goal.bodyTurn = goal.bodyTurn * 0.625 + V3{swayTo, pulse ? -0.25 : 0, 0};
                goal.head = {}, goal.looks = true;
                turnHead(0, -swayTo);
                break;
            }
            case DanceUp:
                face(nullptr, 1);
                if (progress > 0.25) turnHead(1, kSides[pulse] * 0.25);
                break;
            case DanceAcross:
                goal.head = {}, goal.looks = true;
                turnHead(2, kSides[beats >> 1 & 1] * 0.75);
                turnHead(1, kSides[pulse] * 0.25);
                break;
            case Stunned:
                turnHead(beats & 1, beats & 2 ? -0.25 : 0.25);
                break;
            case Fail:
                face(nullptr, 1);
                turnHead(0, 0.25);
                if (pulse) turnHead(1, -0.25);
                break;
            case FailAgain:
                face(nullptr, 1);
                if (progress < 0.675) turnHead(1, 0.75), turnHead(2, kSides[beats & 1] * 0.5);
                break;
            case Bored: face(nullptr, 1); break;
            case BoredAgain:
                if (progress < 0.25 || progress >= 0.75) face(nullptr, 0.25);
                else if (static_cast<int>((progress - 0.25) * 8) & 1) goal.bodyTurn += V3{0, 0.125, 0.25};
                else goal.bodyTurn += V3{0, -0.375, -0.25};
                break;
            default: break;
        }
    }
    limbs.push(goal, height_);
    cues.bits = 0;
    cues.who = {};
    if (!(turn() & 0xf) && (own->kind() == 10 || led)) top_ = limbs.leg * 2.0 * 0.875 * 2.5 * 2.0;
}

// ---- The joints (0x1e5b20)

void Walker::Limbs::push(const Goal& goal, double height) const {
    const Spring spring;
    const Q4 body = turnOfParts(goal.bodyTurn);
    V3 place = goal.bodyPlace;
    Pose on{place + chestAt, body};  // what the legs hang on
    if (hips) {
        const V3 parts{std::clamp((goal.feet[1].z - goal.feet[0].z) * 0.5 - body.x, -0.2, 0.2), 0, std::clamp((goal.feet[1].x - goal.feet[0].x) * -0.125, -0.2, 0.2)};
        const V3 rest = hips->body->rest.position, now = rotate(body, rest);
        place.z = place.z - (now.z - rest.z) * 2.0;
        on = {now + place + chestAt, unit(parts)};
        turnTo(*hips, turnFromTo(body, on.turn), spring);
        if (hindHips) {
            const Q4 back{on.turn.w, -on.turn.x, -on.turn.y, -on.turn.z};
            turnTo(*hindHips, multiply(back, back), spring);
        }
    }
    if (physics::jointOf(*chest).kind() == JointKind::Led) physics::jointOf(*chest).springTo({place, body}, true, true, spring.frequency, spring.damping, kPriority);
    else turnTo(*chest, body, spring);
    pushHead(body, goal.looks ? goal.head : headOf(goal.headTurn));
    for (size_t i = 0; i < 2; i++) {
        if (!four) pushArm(i, goal, body);
        pushLeg(i, goal.feet[i], on, height);
    }
}

void Walker::Limbs::pushHead(const Q4& body, Q4 to) const {  // 0x1e5820
    if (physics::jointOf(*head).kind() != JointKind::Ball) return;
    to = turnFromTo(body, to);
    Spring spring;
    const V3 parts{to.x, to.y, to.z};
    double w = to.w;
    if (const double much = physics::squared(parts); w * std::abs(w) * 2.25 < much) spring.damping = 1, w = std::sqrt(much) * 1.5;
    to = unit(parts, w);
    int necks = 1;
    for (const physics::Frame* f = head->parent; f && f->body->tag == kHead; f = f->parent) necks++;
    if (necks > 1) to = physics::between(Q4{}, 1.0 / necks, to);
    const physics::Frame* f = head;
    do turnTo(*f, to, spring), f = f->parent;
    while (f && f->body->tag == kHead);
}

void Walker::Limbs::pushArm(size_t which, const Goal& goal, const Q4& body) const {  // 0x1e50f0
    const Limb& limb = arms[which];
    if (limb.upper->priority >= kPriority) return;
    const Spring spring;
    const double side = kSides[which], out = -side * 0.707f;
    V3 way = rotateBack(limb.upper->body->rest.turn, rotateBack(body, goal.hands[which]));
    physics::normalize(way);
    way = way * static_cast<double>(arm);
    if (const double in = out * way.y + way.x * 0.707f; in < 0) way.x = way.x - in * 0.707f, way.y = way.y - out * in;  // not through the body
    const double bend = goal.elbows[which];
    Q4 to = physics::bringX(way);
    turnAbout(to, 0, std::clamp((1.0 - way.z / arm) * 0.5 * 2.25 - 0.25, -0.125, 2.0) * side);
    turnAbout(to, 1, bend * 0.25);
    turnTo(*limb.upper, to, spring);
    bendTo(*limb.lower, bend * -side, spring);
    if (limb.end) turnTo(*limb.end, {}, spring);
}

void Walker::Limbs::pushLeg(size_t which, const V3& foot, const Pose& on, double height) const {
    const Limb& limb = legs[which];
    V3 way = point(on, limb.upper->body->rest.position) - (foot * static_cast<double>(leg) + limb.at);
    way.z = way.z - height;
    if (const double in = way.z * 0.866f + way.x * 0.5 - 0.125; in < 0) way.x = way.x - in * 0.5, way.z = way.z - in * 0.866f;
    way = rotateBack(on.turn, way);
    bool flat = foot.z <= -1;
    const double c = between(thigh, shin, physics::squared(way));
    f32 knee = 2.0, hip = 1.0;
    if (c <= -1) {
        flat = flat && c > -1.125;
        knee = hip = 0;
    } else if (c < 0.5) {
        knee = kPi - physics::arcTangent(std::sqrt((1.0 - c) * (1.0 + c)), c);
        hip = knee * shin / (thigh + shin);
    }
    Spring spring;
    if (flat) spring.frequency *= 1.25f;
    Q4 to = bringZThenY(way, rotateBack(on.turn, {0, 1, 0}));
    if (four) {  // the other hind leg does the same, seen from behind
        Q4 hind{to.w, -to.x, to.y, -to.z};
        turnAbout(hind, 1, -hip);
        turnTo(*arms[which ^ 1].upper, hind, spring);
        bendTo(*arms[which ^ 1].lower, -knee, spring);
    }
    turnAbout(to, 1, -hip);
    turnTo(*limb.upper, to, spring);
    bendTo(*limb.lower, knee, spring);
    if (!limb.end) return;
    f32 toe;
    if (flat) {
        const V3 down = rotate(on.turn, way);
        toe = -(knee + (physics::arcTangent(down.x, down.z) - hip));
    }
    if (physics::jointOf(*limb.end).kind() == JointKind::Hinge) {
        bendTo(*limb.end, toe, spring);
    } else {
        Q4 turn;
        turnAbout(turn, 1, toe);
        turnTo(*limb.end, turn, spring);
    }
}

}  // namespace rerun::funcs
