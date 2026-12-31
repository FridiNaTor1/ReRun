// The 24 things that a figure can do (0x2b9d08): when it wants to, what it says, and where they take its head, body and arms. Names are the
// original's. Nearly all go by the music: `halfBeats` counts it.
#include <algorithm>
#include <cmath>

#include "funcs/figure.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::Q4;
using physics::V3;
using world::DriverCues;
using State = Car::State;

constexpr std::array<double, 2> kSides{-1, 1};
constexpr float kSpread = 2.748893738f;  // fingers all closed
enum Mood { Anger, Fear, Excitement, Joy };

const V3 kX{1, 0, 0}, kY{0, 1, 0}, kZ{0, 0, 1};

// ---- What they share

bool allows(const PlaceGoal& goal, float weight) { return goal.weight <= weight; }
bool allows(const TurnGoal& goal, float weight) { return goal.weight <= weight; }
// Whether nothing stronger has any of them; then they are taken
template <typename... Goals>
bool take(float weight, Goals&... goals) {
    if (!(allows(goals, weight) && ...)) return false;
    ((goals.weight = weight), ...);
    return true;
}
bool allFree(const FigurePose& p, float weight) {
    return allows(p.head, weight) && allows(p.body, weight) && allows(p.hands[0], weight) && allows(p.hands[1], weight);
}
bool takeAll(FigurePose& p, float weight) { return take(weight, p.head, p.body, p.hands[0], p.hands[1]); }

size_t sideOf(const V3& way) { return way.y > 0 ? 1 : 0; }
double turnsSides(int32_t n) { return kSides[static_cast<size_t>(n & 1)]; }
f32 quick(const Moment& now) { return now.world.beat.seconds() * 0.625; }
double gone(const Moment& now, uint8_t time) { return static_cast<double>(time - now.self.left) / time; }

// 0x66560: whether it is within 64 m of its car, or of a place 32 m ahead of a player's
bool isNear(const Moment& now, const world::Pack* what) {
    if (!what || !what->active) return false;
    const physics::Pose& own = now.car.frame->place();
    V3 from = own.position;
    if (now.car.pack()->player) {
        const V3 x = axisX(own.turn);
        from = {x.x * 32.0 + from.x, x.y * 32.0 + from.y, x.z * 32.0 + from.z};
    }
    const V3& at = what->root().place().position;
    const double x = from.x - at.x, y = from.y - at.y, z = from.z - at.z;
    return x * x + y * y + z * z < 4096.0;
}

double at(const Moment& now, Mood which) { return now.planner.mood[which]; }
bool has(const Moment& now, uint32_t bits) { return (now.cues.bits & bits) != 0; }
double hurt(const Moment& now) { return now.cues.bits & DriverCues::kHurt; }
double hasHurt(const Moment& now) { return now.cues.bits >> 2 & 3; }
double good(const Moment& now) { return now.cues.bits >> 6 & 3; }
double one(bool is) { return is ? 1.0 : 0.0; }
bool changedTo(const Moment& now, std::initializer_list<State> states) {
    if (!has(now, DriverCues::kStateChanged)) return false;
    for (const State s : states)
        if (now.state() == s) return true;
    return false;
}
bool isAny(const Moment& now, std::initializer_list<State> states) {
    for (const State s : states)
        if (now.state() == s) return true;
    return false;
}

template <int Line, int Per10000>
void says(const Moment& now) {
    now.self.say(Line, static_cast<float>(Per10000) / 10000.0f);
}
template <int Line, int Per10000>
void saysAngrily(const Moment& now) {
    now.self.say(Line, static_cast<float>(Per10000) / 10000.0f);
    now.self.fume();
}
void nothing(const Moment&) {}

// ---- Pointing: 0x673f0

void pointAt(Moment& now, const world::Pack* what) {
    FigurePose& p = now.pose();
    if (!what || !allFree(p, 0.25f)) return;
    p.head.weight = 0.25;
    const V3 way = now.look(what->middle(), true, true);
    if ((now.halfBeats() + 1) & 0x18) return now.face(way, 0.25f, 0.5f, false);
    const size_t side = sideOf(way);
    p.hands[side].weight = 0.25;
    now.point(side, way, 1);
    now.fingers[side] = kSpread, now.thumbs[side] = 0;
    now.face(way, 0.25f, 0.125f, true);
    turnAbout(p.body.turn, 2, -kSides[side]);
}
double pointWish(const Moment& now) {
    return hasHurt(now) + one(has(now, DriverCues::kWasPassed)) + one(has(now, DriverCues::kHasPassed)) + one(has(now, DriverCues::kMet)) + hurt(now);
}

// ---- The actions, by number

double never(const Moment&, bool) { return 0; }
void rests(Moment&, uint8_t) {}

// 1 wave
double waveWish(const Moment& now, bool) {
    if (!isNear(now, now.target())) return 0;
    return ((hasHurt(now) - at(now, Fear) * 0.25) + one(has(now, DriverCues::kWasPassed)) + one(has(now, DriverCues::kHasPassed)) + at(now, Joy)) * 0.375;
}
void wave(Moment& now, uint8_t) {
    constexpr float kWeight = 0.675f;
    FigurePose& p = now.pose();
    const world::Pack* target = now.target();
    if (!target || !allFree(p, kWeight)) return;
    p.head.weight = kWeight;
    const V3 way = now.look(target->middle(), true, true);
    now.face(way, 0.25f, 0.125f, false);
    const int32_t beat = now.halfBeats() >> 1 & 1;
    const size_t side = sideOf(way);
    turnAbout(p.body.turn, 0, (0.25 - turnsSides(beat) * 0.0625) * kSides[side]);
    turnAboutOutside(p.body.turn, 2, kSides[side] * -0.5);
    p.hands[side].weight = kWeight;
    p.hands[side].seconds = quick(now);
    now.point(side, {0.25, (beat * 0.625 + 0.5) * kSides[side], 1}, {0, -kSides[side], 0}, 1);
}

// 2 pointHazard: portable holes, buzz saws, nuclear mines and fly traps
double pointHazardWish(const Moment& now, bool) { return isNear(now, now.planner.hazard.get()) ? at(now, Excitement) + at(now, Fear) + 1.5 : 0.0; }
void pointHazard(Moment& now, uint8_t) {
    const world::Pack* hazard = now.planner.hazard.get();
    pointAt(now, hazard && hazard->active ? hazard : nullptr);
}
// 3 pointPickup
double pointPickupWish(const Moment& now, bool) { return isNear(now, now.planner.prize.get()) ? (at(now, Joy) + 1.0) * 0.375 : 0.0; }
void pointPickup(Moment& now, uint8_t) {
    const world::Pack* prize = now.planner.prize.get();
    pointAt(now, prize && prize->active ? prize : nullptr);
}
// 4 pointFoe, 5 lookFoe: the same, but it says something at the first and wants to for other reasons
double pointFoeWish(const Moment& now, bool) { return isNear(now, now.target()) ? (pointWish(now) + at(now, Anger)) * 0.25 : 0.0; }
double lookFoeWish(const Moment& now, bool) { return isNear(now, now.target()) ? pointWish(now) * 0.375 : 0.0; }
void pointFoe(Moment& now, uint8_t) { pointAt(now, now.target()); }

// 6 flap_wings
double flapWish(const Moment& now, bool) {
    return (one(now.state() == State::Flight) * 3.0 - 1.0) + (at(now, Joy) + at(now, Excitement)) * 0.5 - at(now, Fear);
}
void flap(Moment& now, uint8_t) {
    auto& hands = now.pose().hands;
    if (!take(0.5f, hands[1], hands[0])) return;
    const int32_t beat = now.halfBeats();
    const double up = beat & 1 ? turnsSides(beat >> 1) : 0.0;
    for (size_t i = 0; i < 2; i++) {
        hands[i].turn = bringXY({0, kSides[i], up}, kX);
        const V3 x = axisX(hands[i].turn);
        hands[i].place = {x.x * now.reach, x.y * now.reach, x.z * now.reach};
        hands[i].seconds = 0.25;
    }
}

// 7 shake_fist
double fistWish(const Moment& now, bool is) {
    return isNear(now, now.target()) ? (one(has(now, DriverCues::kMet)) + hurt(now)) * 2.0 + at(now, Anger) + one(is) : 0.0;
}
void shakeFist(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    const world::Pack* target = now.target();
    if (!target || !allFree(p, 0.5f)) return;
    p.head.weight = 0.5;
    const V3 way = now.look(target->middle(), true, true);
    const size_t side = sideOf(way);
    p.hands[side].weight = 0.5;
    p.hands[side].seconds = now.world.beat.seconds() * 0.375;
    const int32_t beat = now.halfBeats();
    const bool forth = beat & 1;
    now.point(side, {forth ? 1.0 : -0.125, kSides[side] * 0.375, 1}, forth ? 1.0f : 0.875f);
    now.face(way, 0.25f, 0.125f, true);
    turnAbout(p.body.turn, 1, turnsSides(beat) * 0.125);
}

// 8 handsForward: before it hits something
double handsForwardWish(const Moment& now, bool is) {
    const bool on = changedTo(now, {State::Brake}) || is || has(now, DriverCues::kHitHard | DriverCues::kBrokeSomething | DriverCues::kThreatened | DriverCues::kMet);
    return on ? (at(now, Fear) + 1.0) * 0.5 : 0.0;
}
void handsForward(Moment& now, uint8_t) {
    auto& hands = now.pose().hands;
    if (!take(0.5f, hands[1], hands[0])) return;
    V3 way{1, 0, 0.5};
    physics::normalize(way);
    for (size_t i = 0; i < 2; i++) {
        hands[i].seconds = 0.125;
        hands[i].place = {way.x * now.reach, way.y * now.reach, way.z * now.reach};
        hands[i].fromRest = false;
        hands[i].turn = bringXY(kZ, i ? -kY : kY);
    }
}

// 9 raise_arms_high
double raiseArmsWish(const Moment& now, bool is) {
    const bool on = changedTo(now, {State::Brake, State::Gallop, State::Flight, State::Spinout}) || is ||
                    has(now, DriverCues::kHitHard | DriverCues::kBrokeSomething | DriverCues::kThreatened | DriverCues::kMet);
    return on ? (at(now, Excitement) + 1.0) * 0.5 + 2.0 * one(has(now, DriverCues::kThreatened)) + one(!now.self.holds) : 0.0;
}
void raiseArms(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    if (!take(0.5f, p.head, p.hands[1], p.hands[0])) return;
    if (now.self.looksAt && ((now.halfBeats() + 1) & 6) == 0) now.look(now.self.looksAt->root().place().position, true, false);
    else turnAbout(p.head.turn, 1, -1);
    p.hands[1].seconds = p.hands[0].seconds = p.head.seconds = 0.125;
    now.point(1, {0, 0.25, 1}, 1);
    now.point(0, {0, -0.25, 1}, 1);
}

// 10 holdOn: it hangs behind the steering wheel like a flag
double holdOnWish(const Moment& now, bool is) {
    if (!now.self.holds || !(now.car.car.thrust >= 0.75)) return 0;
    const bool fast = physics::squared(now.car.frame->speed().linear) > 1024.0;
    if (!is && !(isAny(now, {State::FromCruise, State::Flight, State::Gallop, State::Turn}) && fast) && now.state() != State::FromStop) return 0;
    return one(now.state() == State::Flight) + one(now.state() == State::Gallop) + at(now, Excitement) + 1.0;
}
void holdOn(Moment& now, uint8_t) {
    const V3 a = intoAxes(now.carAxes, now.push.linear);
    const bool torn = now.state() == State::FromStop || a.x * a.x + a.y * a.y * 0.25 + a.z * a.z > 256.0 ||
                      (now.car.car.thrust > 0.75 && physics::squared(now.carPack.root().speed().linear) > 576.0) ||
                      isAny(now, {State::Gallop, State::Flight});
    if (!torn || !now.wheel) return void(now.self.left = 0);
    const V3 &wheel = now.wheel->body->rest.position, &neck = now.head.body->rest.position;
    const double exact = std::sqrt(neck.x * neck.x + neck.y * neck.y + neck.z * neck.z) * 0.875 + now.reach;
    const f32 length = exact;
    const V3 body{now.carAxes[0].x * exact, now.carAxes[0].y * length, now.carAxes[0].z * length};
    const V3 wind = -now.seat.speed.linear - now.push.linear;
    V3 way = intoAxes(now.carAxes, wind + cross(now.push.angular, body));
    const f32 flat = std::sqrt(way.y * way.y + way.x * way.x);
    if (!(flat * -0.375 <= way.z)) return void(now.self.left = 0);
    PlaceGoal& goal = now.pose().body;
    if (!take(0.875f, goal)) return;
    const f32 least = flat * 0.125;
    if (way.z < least) way.z = least;
    physics::normalize(way);
    if (way.x > -0.125) return;
    goal.seconds = 0.25, goal.damping = 0.5;
    way = {way.x * length, way.y * length, way.z * length};
    const V3& own = now.own.pack->place.position;
    goal.place = {(way.x + wheel.x) - own.x, f32(way.y + wheel.y) - own.y, f32(way.z + f32(wheel.z + 0.125)) - own.z};
    goal.turn = physics::bringZ(-way);
}

// 11 raise_one_arm
double raiseArmWish(const Moment& now, bool is) {
    const bool on = isAny(now, {State::FromStop, State::Gallop, State::Flight, State::Spinout, State::FromCruise}) || is ||
                    has(now, DriverCues::kBrokeSomething | DriverCues::kThreatened);
    return on ? (at(now, Joy) + at(now, Excitement) + 1.0) * 0.5 + one(!now.self.holds) - at(now, Fear) : 0.0;
}
void raiseArm(Moment& now, uint8_t) {
    auto& hands = now.pose().hands;
    if (!allows(hands[1], 0.5f) || !allows(hands[0], 0.5f)) return;
    const size_t side = ~(now.world.ticks() >> 9) & 1;
    now.point(side, {0, kSides[side], 1.25}, 1);
    hands[side].weight = 0.5;
    hands[side].seconds = 0.125;
}

// 12 to 14 euphoria0 to 2
bool euphoric(const Moment& now, bool is) { return hasHurt(now) >= 2 || has(now, DriverCues::kTookFlag | DriverCues::kPleased) || is; }
double euphoria0Wish(const Moment& now, bool is) { return euphoric(now, is) ? one(is) * 2.0 + at(now, Joy) + 0.75 : 0.0; }
double euphoria1Wish(const Moment& now, bool is) { return euphoric(now, is) ? one(is) * 2.0 + (at(now, Excitement) + at(now, Anger)) * 0.5 + 1.25 : 0.0; }
double euphoria2Wish(const Moment& now, bool is) { return euphoric(now, is) ? one(is) * 2.0 + at(now, Joy) + 1.25 : 0.0; }
void euphoria0(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    if (!take(0.5f, p.head, p.body)) return;
    const V3 way = now.look(now.cameraPlace(), false, false);
    const int32_t beat = now.halfBeats();
    turnAbout(p.head.turn, 1, turnsSides(beat) * 0.25);
    now.face(way, 0.5f, 0.125f, false);
    turnAbout(p.body.turn, 1, -0.25);
    p.body.seconds = p.head.seconds = quick(now);
    p.body.damping = 1.0;
    p.head.damping = beat & 1 ? 0.25 : 1.0;
}
void euphoria1(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    const int32_t since = now.halfBeats() - 2 * now.self.beganAt;
    const int32_t step = std::min((since + 1) >> 1, 5);
    if (!takeAll(p, 0.5f)) return;
    const auto side = static_cast<size_t>(step & 1);
    now.point(side, {0.125, kSides[side] * 0.75, 1}, 1);
    PlaceGoal& other = p.hands[side ^ 1];
    other.place = {now.reach * 0.25, 0, 0};
    other.fromRest = other.fromShoulder = true;
    p.body.seconds = p.head.seconds = p.hands[0].seconds = p.hands[1].seconds = quick(now);
    turnAbout(p.body.turn, 0, kSides[side] * 0.5);
    if (step == 5 && (since & 1)) turnAbout(p.body.turn, 1, -0.5);
    if (step == 5 || (since & 1)) turnAbout(p.head.turn, 1, -1);
    turnAbout(p.head.turn, 2, -kSides[side]);
    p.head.fromRest = false;
}
void euphoria2(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    const int32_t since = now.halfBeats() - 2 * now.self.beganAt;
    PlaceGoal& hand = p.hands[0];
    if (!take(0.5f, hand, p.body, p.head)) return;
    const int32_t step = std::min((since + 1) >> 1, 5);
    p.head.fromRest = false;
    hand.fromRest = hand.fromShoulder = true;
    turnAbout(p.head.turn, 1, step == 5 ? -1.0 : step & 1 ? -0.75 : -0.125);
    if (step == 5 && (since & 1)) turnAbout(p.body.turn, 1, -0.5);
    now.fingers[0] = now.thumbs[0] = kSpread;
    hand.seconds = p.body.seconds = p.head.seconds = quick(now);
    if (step & 1) {
        hand.turn = physics::along({0.125, -0.5, 1});
        const V3 x = axisX(hand.turn);
        hand.place = {x.x * now.reach, x.y * now.reach, x.z * now.reach};
        turnAbout(p.body.turn, 2, 0.75);
        turnAbout(p.body.turn, 0, -0.5);
    } else {
        hand.turn = physics::along({1, 0.125, 1});
        hand.place = {now.reach * 0.5, now.reach * -0.125, 0};
        turnAbout(p.body.turn, 2, -0.75);
        turnAbout(p.body.turn, 0, 0.25);
    }
}

// 15 to 17 victoryDance0 to 2
double danceWish(const Moment& now, bool is) {
    return hasHurt(now) >= 2 || good(now) > 1 || is ? one(is) * 2.0 + at(now, Joy) + at(now, Anger) + 2.0 : 0.0;
}
void dance0(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    if (!takeAll(p, 0.5f)) return;
    const f32 seconds = quick(now);
    p.head.seconds = p.body.seconds = seconds;
    p.head.fromRest = false;
    turnAbout(p.head.turn, 1, -0.375);
    const int32_t beat = now.halfBeats();
    const double lean = turnsSides(beat >> 1) * -0.375;
    turnAbout(p.body.turn, 0, lean);
    if (beat & 1) turnAbout(p.body.turn, 1, -0.625);
    for (size_t i = 0; i < 2; i++) {
        V3 way{0.5, kSides[i] * 0.375, 1};
        turnAbout(way, 0, lean * -2.0);
        p.hands[i].seconds = seconds;
        now.point(i, way, {-0.125, -kSides[i], 0}, 1);
    }
}
void dance1(Moment& now, uint8_t time) {  // its hands go to the camera, then up
    FigurePose& p = now.pose();
    if (!takeAll(p, 0.5f)) return;
    const V3 way = now.look(now.cameraPlace(), false, false);
    now.face(way, 0.5f, -1, false);
    if (gone(now, time) > 0.25) {
        for (size_t i = 0; i < 2; i++) {
            V3 aside = way;
            turnAbout(aside, 2, kSides[i] * -0.125);
            now.point(i, aside, 1, false);
            p.hands[i].seconds = 0.125, p.hands[i].damping = 1.0;
        }
        turnAbout(p.head.turn, 1, turnsSides(now.halfBeats()) * 0.25);
        p.body.seconds = p.head.seconds = 0.15f;
        return;
    }
    now.point(0, {0.125, -0.5, 2}, 0.875f);
    now.point(1, {0.125, 0.5, 2}, 0.875f);
    p.hands[0].seconds = p.hands[1].seconds = p.body.seconds = p.head.seconds = 0.2f;
}
void dance2(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    if (!takeAll(p, 0.5f)) return;
    const int32_t beat = now.halfBeats();
    const V3 way = now.look(now.cameraPlace(), false, false);
    const f32 seconds = quick(now);
    turnAbout(p.head.turn, 1, turnsSides(beat) * 0.375);
    now.face(way, 0.5f, -1, false);
    turnAbout(p.body.turn, 1, -0.0625);
    const int32_t side = beat >> 1 & 1;
    turnAbout(p.body.turn, 0, turnsSides(side) * 0.0625);
    for (size_t i = 0; i < 2; i++) {
        p.hands[i].seconds = seconds;
        now.point(i, {2, 0, static_cast<int32_t>(i) == side ? 1.0 : 0.0}, {0, -1, 0}, 1);
    }
    p.body.seconds = p.head.seconds = seconds;
}

// 18 signal_turn
double signalWish(const Moment& now, bool) { return changedTo(now, {State::Turn}) ? at(now, Joy) * 0.25 + (0.5 - at(now, Fear) * 0.25) : 0.0; }
void signalTurn(Moment& now, uint8_t) {
    auto& hands = now.pose().hands;
    if (!allows(hands[1], 0.5f) || !allows(hands[0], 0.5f)) return;
    const size_t side = now.car.car.steer > 0 ? 1 : 0;
    hands[side].weight = 0.5;
    now.point(side, {0, kSides[side], 0}, 1, false);
}

// 19 stunned
double stunnedWish(const Moment& now, bool is) { return has(now, DriverCues::kHurt | DriverCues::kHurtByNobody) || is ? 2.0 : 0.0; }
void stunned(Moment& now, uint8_t) {
    TurnGoal& head = now.pose().head;
    if (!take(0.65f, head)) return;
    const uint32_t quarter = now.world.ticks() >> 6 & 3;
    turnAbout(head.turn, quarter & 1 ? 1 : 0, quarter < 2 ? 0.75 : -0.75);
    head.seconds = 0.675f, head.damping = 0.25;
}

// 20, 21 fail0, fail1
double failWish(const Moment& now, bool is, uint32_t hurts) {
    const bool helpless = has(now, DriverCues::kHelpless);
    return has(now, hurts | DriverCues::kHurtByNobody | DriverCues::kFellBack) || helpless || is ? (one(helpless) + 1.0) * 2.0 + one(is) * 2.0 : 0.0;
}
double fail0Wish(const Moment& now, bool is) { return failWish(now, is, DriverCues::kHurt); }
double fail1Wish(const Moment& now, bool is) { return failWish(now, is, 0); }
void fail0(Moment& now, uint8_t) {
    FigurePose& p = now.pose();
    if (!takeAll(p, 0.65f)) return;
    const V3 way = now.look(now.cameraPlace(), false, false);
    turnAbout(p.head.turn, 0, turnsSides(now.halfBeats()) * 0.5);
    now.face(way, 0.65f, -4, false);
    now.point(0, {0, -1, 0.25}, 1);
    now.point(1, {0, 1, 0.25}, 1);
    p.hands[0].seconds = p.hands[1].seconds = p.body.seconds = p.head.seconds = 0.25;
}
void fail1(Moment& now, uint8_t time) {
    FigurePose& p = now.pose();
    if (!takeAll(p, 0.65f)) return;
    const V3 way = now.look(now.cameraPlace(), false, false);
    if (gone(now, time) < 0.675f) {
        turnAbout(p.head.turn, 1, 0.75);
        turnAbout(p.head.turn, 2, now.halfBeats() & 1 ? 1.5 : -1.5);
    }
    now.face(way, 0.65f, -4, false);
    p.body.seconds = p.head.seconds = 0.25;
    now.point(0, {0.25, -0.125, -1}, 1);
    now.point(1, {0.25, 0.125, -1}, 1);
}

// 22, 23 bored0, bored1
double boredWish(const Moment& now, bool) { return 0.0625 - at(now, Excitement); }
void bored0(Moment& now, uint8_t time) {
    FigurePose& p = now.pose();
    if (!allFree(p, 0.5f)) return;
    p.head.weight = 0.5;
    const double part = gone(now, time);
    const V3 way = now.look(now.cameraPlace(), false, false);
    if (part <= 0.2f) return now.face(way, 0.5f, 0.125f, false);
    take(0.5f, p.body, p.hands[1], p.hands[0]);
    now.face(way, 0.5f, -1, false);
    p.hands[1].seconds = p.hands[0].seconds = 0.2f;
    if (part <= 0.675f) {
        now.point(0, {0.125, (~now.halfBeats() & 1) * 0.5 - 0.75, 1}, 1);
        now.point(1, {0, 0.25, -1}, 1);
    } else {
        now.point(0, {0, -1, 0.25}, 1);
        now.point(1, {0, 1, 0.25}, 1);
    }
}
void bored1(Moment& now, uint8_t time) {
    FigurePose& p = now.pose();
    if (!allFree(p, 0.5f)) return;
    p.head.weight = 0.5;
    const double part = gone(now, time);
    if (part < 0.25 || part >= 0.75) return now.face(now.look(now.cameraPlace(), false, false), 0.5f, 0.125f, false);
    take(0.5f, p.body, p.hands[0]);
    p.hands[0].seconds = p.body.seconds = 0.375;
    const bool odd = physics::toNearest((f32(part) - 0.25) * 8.0 - 0.5) & 1;
    turnAbout(p.body.turn, 2, odd ? 0.5 : -0.5);
    turnAbout(p.body.turn, 1, odd ? 0.25 : -0.75);
    if (odd) now.point(0, {1, -0.125, 0.125}, 1);
    else now.point(0, {-0.25, -0.125, 1}, 0.9f);
}

void fumes(const Moment& now) { now.self.fume(); }

}  // namespace

const std::array<FigureAction, Figure::kActions> kFigureActions{{
    {150, 16, never, nothing, rests},
    {90, 12, waveWish, says<3, 2500>, wave},
    {75, 5, pointHazardWish, says<7, 625>, pointHazard},
    {75, 5, pointPickupWish, nothing, pointPickup},
    {75, 5, pointFoeWish, says<3, 1250>, pointFoe},
    {75, 5, lookFoeWish, nothing, pointFoe},
    {90, 16, flapWish, says<7, 625>, flap},
    {90, 4, fistWish, saysAngrily<3, 2500>, shakeFist},
    {37, 6, handsForwardWish, fumes, handsForward},
    {37, 6, raiseArmsWish, saysAngrily<7, 625>, raiseArms},
    {30, 12, holdOnWish, saysAngrily<7, 1250>, holdOn},
    {37, 8, raiseArmWish, nothing, raiseArm},
    {90, 12, euphoria0Wish, says<1, 2000>, euphoria0},
    {120, 12, euphoria1Wish, says<1, 2500>, euphoria1},
    {90, 12, euphoria2Wish, nothing, euphoria2},
    {120, 12, danceWish, says<1, 2000>, dance0},
    {75, 12, danceWish, says<1, 2000>, dance1},
    {75, 12, danceWish, says<1, 2500>, dance2},
    {30, 32, signalWish, nothing, signalTurn},
    {90, 16, stunnedWish, says<0, 2500>, stunned},
    {60, 16, fail0Wish, says<0, 2500>, fail0},
    {75, 16, fail1Wish, says<0, 2500>, fail1},
    {90, 48, boredWish, nothing, bored0},
    {120, 48, boredWish, nothing, bored1},
}};

}  // namespace rerun::funcs
