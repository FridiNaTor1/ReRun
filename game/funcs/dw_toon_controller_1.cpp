// The figure in a car. What it does is in parts/figure_actions.cpp, how it moves its joints in parts/figure_posture.cpp.
// Of the original's own things three are not here. +1ac: a line for one who carries much (0x40006), whose conditions exclude each other (0x6c758). +20: a second sequence beside the one for the horn, which nothing makes. And what only its
// programmers saw (`toonVerbose`, `toonActionFixed`, 0x2b9c90 to 0x2b9c94).
#include "funcs/figure.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/figure_joints.h"
#include "funcs/key_frame.h"
#include "funcs/mount.h"
#include "funcs/speed_liner.h"
#include "funcs/switches.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::funcs {

using namespace figure;
using physics::f32;
using physics::JointKind;
using physics::Motion;
using physics::Pose;
using physics::Q4;
using physics::V3;
using world::DriverCues;
using world::Pack;
using State = Car::State;

FigurePose::FigurePose() {
    for (PlaceGoal& hand : hands) hand.seconds = 0.325f, hand.damping = 0.875;
    body.seconds = 0.25, body.damping = 0.875;
    head.seconds = 0.2f, head.damping = 0.875;
    for (TurnGoal& leg : legs) leg.seconds = 0.325f, leg.damping = 0.875;
}

void Figure::Shared::load(world::Fields& f) {
    f("steer_hand_lc", handOnWheel);
    f("accHeadGain", headGain);
    f("accShiftGain", shiftGain);
    f("yShiftRange", mostAside);
    f("zShiftRange", mostDown);
    f("turnLeanGain", leanGain);
    f("relaxedPitch", relaxed);
    f("characterId", character);
}

Figure* figureOn(const Pack& pack, bool attached) { return dynamic_cast<Figure*>(pack.find("dw_toon_controller_1", attached)); }

// ---- Where it sits

void Figure::runs(bool) {
    pack()->setSignal(1, 1);
    pose = {};
    sequence.reset();
    looksAt = {};
    rests.fill(1);
    quietUntil = static_cast<float>(static_cast<double>(world.time()) + 8.0);
    left = 5;
    action = 0;
    animated = false;
    carState = State::Flight;
}

void Figure::packActive(bool active) {
    if (active) return findCar();
    checkLinks();  // the original does the common part first
    planner = {}, car = {};
    if (holds) {
        sayNow();
        say(9, 0.375f, 0);
        say(8, 1);
    }
    holds = false;
}

// 0x6afe0
void Figure::findCar() {
    checkLinks();
    planner = {}, car = {};
    holds = axe = false;
    const physics::Frame& own = *frame->body;
    Pack& ownPack = *pack();
    car = dynamic_cast<Car*>(ownPack.rootPack()->find("rtf_car"));
    if (!car) return;
    car->driver = this;
    if (!own.parent || own.children.empty()) return void(car = {});
    const physics::Frame& seat = *own.parent;
    for (const world::Ref<Pack>& gear : seat.pack->owner->children) axe |= gear->kind() == 9 && gear->find("dp_weaponAxe", false);
    planner = plannerOf(*car->pack());
    // The original asks for a wheel, a planner and a joint that others lead, and takes the rest for granted: arms, a head, legs
    const auto below = [](const physics::Frame& of, size_t child) { return child < of.children.size() ? of.children[child] : nullptr; };
    const auto whole = [&](size_t child) {
        const physics::Frame* lower = below(own, child) ? below(*below(own, child), 0) : nullptr;
        return lower && below(*lower, 0);
    };
    if (seat.children.empty() || !planner || kindOf(own) != JointKind::Led || !whole(0) || !whole(1) || own.children.size() < 5) {
        planner = {}, car = {};
        return;
    }
    holds = kindOf(*seat.children[0]) == JointKind::Hinge;
    const auto length = [](const V3& v) { return std::sqrt(v.z * v.z + v.y * v.y + v.x * v.x); };
    const physics::Frame& forearm = *own.children[1]->children[0];
    Shared& n = nature();
    const double upper = length(forearm.body->rest.position);
    n.upperArm = upper;
    n.reach = length(forearm.children[0]->body->rest.position) + upper;
    for (const world::Ref<Func>& func : seat.pack->owner->funcs)
        if (const auto* mount = dynamic_cast<const Mount*>(func.get()); mount && mount->data().hold == 2) {
            height = mount->shared->place.position.z;
            break;
        }
    if (!holds) {
        const physics::Box box = physics::pictureBox(*ownPack.body->data, *own.data);
        height = height - ((box.centre.z - box.half.z) + 0.85f);
    }
    ownPack.body->place.position.z = height;
    V3& relaxed = n.relaxed;
    if (relaxed.z * relaxed.z + relaxed.y * relaxed.y + relaxed.x * relaxed.x != 0) return;
    const V3 body = axisZ(nowOf(own).way.turn);
    relaxed.x = physics::arcTangent(body.x, body.z);
    const physics::Frame& leg = *own.children[4];
    V3 hip{0, 0, 1};
    if (const JointKind kind = kindOf(leg); kind == JointKind::Led || kind == JointKind::Ball) hip = axisZ(nowOf(leg).way.turn);
    relaxed.y = physics::arcTangent(hip.x, hip.z) + relaxed.x;
    if (leg.children.empty() || kindOf(*leg.children[0]) != JointKind::Hinge) return;
    physics::JointMemory knee{};
    physics::jointOf(*leg.children[0]).remember(knee);
    relaxed.z = knee[0];
}

void Figure::receive(const world::Message& message, const world::Delivery& delivery) {
    if (message.kind == world::MessageKind::Spawned) {
        if (!pack()->active) height = pack()->body->place.position.z;
    } else if (message.kind == world::MessageKind::Damage) {
        const Pack& root = *pack()->rootPack();
        if (static_cast<const world::Damage&>(message).newState == 5 && root.player && root.lastDamage && root.lastDamage->by)
            if (Figure* other = figureOn(*root.lastDamage->by)) {  // who has done it is glad
                other->sayNow();
                other->say(2, 4);
            }
    }
    Func::receive(message, delivery);
}

// ---- What it says

bool Figure::concernsAPlayer(const Pack& root) const {
    if (root.player) return true;
    for (const world::Ref<world::Camera>& camera : world.cameras) {
        Pack* watched = camera->watched.get();
        if (!watched) continue;
        if (watched == &root) return true;
        if (const Figure* figure = figureOn(*watched); figure && figure->looksAt == &root) return true;
        if (const Planner* driver = plannerOf(*watched); driver && (driver->enemy == &root || driver->aims[0] == &root || driver->aims[1] == &root)) return true;
    }
    return false;
}

bool Figure::say(int line, float chance, int variant) {
    if (world.time() < quietUntil || !frame) return false;
    const double luck = part(world.gestures());
    // One camera for each view on the screen in the original. Those of players on other machines would make drivers quieter the more there are
    double all = 1;
    for (int i = 0; i < world.setup.viewsOnScreen; i++) all *= chance;
    if (!(luck <= all)) return false;
    const Pack& root = *pack()->rootPack();
    if (chance < 1 && !concernsAPlayer(root)) return false;
    quietUntil = static_cast<float>(static_cast<double>(world.time()) + 8.0);
    V3 place = root.root().place().position;
    if (chance >= 2) {
        if (const world::Camera* camera = world::nearestCamera(world, place)) {
            const V3& eye = camera->place.position;
            const f32 x = eye.x - place.x, y = eye.y - place.y, z = eye.z - place.z;
            if (x * x + y * y + z * z >= 1024.0) place = axisX(camera->place.turn) + eye;
        }
    }
    const int character = nature().character;
    if (character < 0 || line >= 10) return false;
    world.spoken.push_back({static_cast<uint8_t>(character), static_cast<uint8_t>(line), static_cast<int8_t>(variant), place, chance >= 3});
    return true;
}

void Figure::fume() {
    if ((world.ticks() & spread & 0x180) == 0) fumesUntil = static_cast<float>(static_cast<double>(world.time()) + 0.375);
}

// ---- What a step goes by

int32_t Moment::halfBeats() const {
    const double beats = static_cast<double>(world.beat.count()) - 0.041666668f;
    return physics::toNearest(beats + beats - 0.5);
}

const Pack* Moment::target() const {
    if (self.looksAt && self.looksAt->active) return self.looksAt.get();
    if (planner.enemy && planner.enemy->active) return planner.enemy.get();
    return nullptr;
}

V3 Moment::cameraPlace() const {
    const world::Camera* camera = world.cameraOf(&carPack);
    if (!camera && self.looksAt) camera = world.cameraOf(self.looksAt.get());
    if (!camera && planner.enemy) camera = world.cameraOf(planner.enemy.get());
    if (!camera) camera = world::nearestCamera(world, head.pose.position);
    if (camera) return camera->place.position;
    const V3 &at = seat.pose.position, &x = carAxes[0];
    return {x.x * 8.0 + at.x, x.y * 8.0 + at.y, x.z * 8.0 + at.z + 4.0};
}

V3 Moment::look(const V3& at, bool front, bool glances) const {
    const physics::AxesPlace eyes{head.pose.position, ownAxes};
    const auto wayTo = [&](const V3& place) {
        V3 way = pointBack(eyes, place);
        if (front) onlyAhead(way);
        return way;
    };
    const V3 way = wayTo(at), up{ownAxes[0].z, ownAxes[1].z, ownAxes[2].z};
    TurnGoal& goal = pose().head;
    if (glances && (halfBeats() & 0xe) == 0) {
        goal.turn = bringXY(wayTo(cameraPlace()), up);
        goal.seconds = 0.125;
    } else {
        goal.turn = bringXY(way, up);
    }
    goal.fromRest = true;
    return way;
}

void Moment::face(const V3& way, float weight, float front, bool leans) const {
    PlaceGoal& body = pose().body;
    if (weight < body.weight) return;
    body.weight = weight;
    const double aside = std::abs(way.y);
    const f32 least = front * aside;
    V3 to{way.x, way.y, 0};
    if (way.x < least) {
        to.x = least;
        if (aside <= way.x * -0.25) {  // right behind it: over the shoulder that is nearer to where its head looks
            const V3 x = axisX(head.parent->pose.turn);
            to = {front, x.x * carAxes[1].x + x.y * carAxes[1].y + x.z * carAxes[1].z <= 0 ? -1.0 : 1.0, 0};
        }
    }
    body.turn = along(to);
    if (leans && to.x > 0 && self.holds) turnAbout(body.turn, 1, 0.3926991f);
}

V3 Moment::reachTo(const Q4& turn, float far) const {
    const V3 x = axisX(turn);
    return {x.x * reach * far, f32(x.y * reach) * far, f32(x.z * reach) * far};
}
void Moment::point(size_t hand, const V3& way, float far, bool fromRest) const {
    PlaceGoal& goal = pose().hands[hand];
    goal.turn = physics::bringX(way);
    goal.fromRest = fromRest;
    goal.place = reachTo(goal.turn, far);
}
void Moment::point(size_t hand, const V3& way, const V3& palm, float far) const {
    point(hand, way, far);
    PlaceGoal& goal = pose().hands[hand];
    goal.turn = bringXY(way, palm);
    goal.place = reachTo(goal.turn, far);
}

// ---- What it does

// What it has seen changes its mood
void Figure::feel(DriverCues& cues) {
    auto& mood = planner->mood;
    const auto rises = [](float& m, double by) { m = static_cast<float>((1.0 - m) * by + m); };
    enum { Anger, Fear, Excitement, Joy };
    const uint32_t bits = cues.bits;
    const auto much = [bits](int shift) { return bits >> shift & 3; };
    const auto by = [](uint32_t n) { return n == 1 ? 0.25 : 1.0; };
    if (const uint32_t n = much(2)) {
        rises(mood[Excitement], by(n)), rises(mood[Joy], by(n));
    } else if (const uint32_t hurt = much(0)) {
        rises(mood[Excitement], by(hurt)), rises(mood[Anger], by(hurt)), rises(mood[Fear], by(hurt));
    } else if (const uint32_t won = much(6)) {
        rises(mood[Joy], by(won)), rises(mood[Excitement], by(won) * 0.5);
    } else if (const uint32_t lost = much(8)) {
        mood[Joy] = static_cast<float>(-static_cast<double>(mood[Joy]) * by(lost) + mood[Joy]);
        rises(mood[Excitement], by(lost) * 0.5);
    } else if (bits & DriverCues::kMet) {
        rises(mood[Excitement], 0.5);
    } else if (bits & DriverCues::kTook) {
        rises(mood[Excitement], 0.625), rises(mood[Joy], 0.625);
    } else if (bits & DriverCues::kTookFlag) {
        rises(mood[Excitement], 0.875), rises(mood[Joy], 0.875);
    }
}

void Figure::changeTo(uint8_t to, const Moment& now) {
    if (to == action) return;
    Pack& own = *pack();
    rests[action] = kFigureActions[action].rest;
    if (animated) switchSlot(own, static_cast<uint8_t>(action + 0x18), false);
    if (now.cues.who || to == 0) looksAt = now.cues.who;
    action = to;
    left = kFigureActions[to].time;
    animated = false;
    beganAt = now.halfBeats() >> 1;
    const uint32_t bit = 1u << ((to - 1) & 31);
    turns ^= bit;
    if (to != 0 && holds && !sequence && (turns & bit)) {
        const auto slotOf = static_cast<uint8_t>(to + 0x18);
        for (const world::Ref<Func>& func : own.funcs) {
            const world::Ref<Animation> animation = func->slot == slotOf ? dynamic_cast<Animation*>(func.get()) : nullptr;
            if (!animation || animation->begins() != 0) continue;
            switchSlot(own, slotOf, true);
            left = static_cast<uint8_t>(physics::toNearest(static_cast<double>(animation->ends()) * 30.0));
            animated = true;
            break;
        }
    }
    kFigureActions[to].begin(now);
}

void Figure::choose(Moment& now) {
    DriverCues& cues = now.cues;
    if ((cues.bits & DriverCues::kTookFlag) && worthOf(*pack()) > 6.0) sayNow();
    const auto showOff = [&](float anger) {
        cues.bits = (cues.bits & ~DriverCues::kHasHurt) | 8;
        planner->mood[0] = anger;
    };
    if (cues.bits & DriverCues::kGreets) {
        const uint32_t luck = world.gestures().next();
        sayNow();
        if ((luck & 7) == 0) {
            const bool one = world.gestures().next() & 1;
            say(9, 2, one ? 2 : 3);
        } else {
            say(1, 2);
        }
        showOff(4);
    }
    if (cues.bits & DriverCues::kTaunts) {
        sayNow();
        fume();
        say(3, 1);
        showOff(2);
    }
    const auto much = [&](int shift) { return cues.bits >> shift & 3; };
    if (const uint32_t n = much(2)) {
        const float chance = n == 1 ? 0.25f : 0.75f;
        say(2, chance), say(1, chance), say(3, 0.125f);
    }
    if (const uint32_t n = much(0)) {
        const float chance = n == 1 ? 0.25f : 0.75f;
        say(8, chance), say(0, chance), say(3, 0.125f);
        if (n > 1) fume();
    }
    if (cues.bits & DriverCues::kThreatened) fume(), say(7, 0.75f);
    if (const uint32_t n = much(6)) say(1, n == 1 ? 0.125f : 0.5f);
    if (const uint32_t n = much(8)) say(0, n == 1 ? 0.125f : 0.5f);
    if (cues.bits & DriverCues::kMet) say(3, 0.375f), say(8, 0.25f);
    if (cues.bits & DriverCues::kHurtByNobody) say(8, 0.125f), say(7, 0.125f);
    if (cues.bits & DriverCues::kBrokeSomething) say(7, 0.25f);
    if (cues.bits & DriverCues::kHasPassed) say(4, 0.625f);
    if (cues.bits & DriverCues::kWasPassed) say(5, 0.625f);

    f32 best = part(world.gestures());
    uint8_t chosen = 0;
    for (uint8_t i = 0; i < kActions; i++) {
        if (rests[i]) continue;
        const bool is = i == action;
        const double wish = kFigureActions[i].wish(now, is);
        const double value = ((is ? 0.5 : 0.0) + part(world.gestures())) * wish;
        if (value > best) best = value, chosen = i;
        else if (is && chosen == 0 && value > 0) chosen = action;
    }
    changeTo(chosen, now);
}

// Whether a sequence takes the place of its actions
bool Figure::act(Moment& now) {
    if (left && --left == 0) rests[action] = kFigureActions[action].rest;
    if (sequence) {
        if (action != 0) changeTo(0, now);
        return true;
    }
    if (!(world.ticks() & 0x7f))
        for (uint8_t& rest : rests)
            if (rest) rest--;
    if ((left == 0 && world.beat.struck()) || now.cues.bits) choose(now);
    if (!animated) kFigureActions[action].work(now, kFigureActions[action].time);
    return false;
}

// ---- The horn

namespace {
void soundTheHorn(world::World&, world::Object* car, int) {
    if (auto* of = dynamic_cast<Car*>(car)) of->honk();
}
}  // namespace

void Figure::beginSequence() {
    sequence = std::make_unique<Sequence>();
    sequence->began = world.time();
    if (auto* lines = dynamic_cast<SpeedLines*>(pack()->find("dwSpeedLiner", false))) lines->rest(0.5f);
}

void Figure::honk() {
    beginSequence();
    const size_t which = world.ticks() >> 10 & 1;
    const double side = kSides[which], reach = nature().reach;
    // One hand up, then down on it, and the head goes with it
    const auto add = [&](const V3& hand, const Q4& head, const Q4& body, float until) {
        Sequence::Part& to = sequence->parts.emplace_back();
        to.until = until;
        PlaceGoal& h = to.pose.hands[which];
        h.place = hand, h.turn = along(hand), h.fromRest = false;
        h.weight = 1.0, h.seconds = 0.075f, h.damping = 1.0;
        to.pose.head.turn = head, to.pose.body.turn = body;
        to.pose.body.fromRest = false;
        const auto weigh = [](auto& goal) { goal.weight = 0.375, goal.seconds = 0.075f, goal.damping = 1.0; };
        weigh(to.pose.head), weigh(to.pose.body);
    };
    V3 up{-0.25, side * 0.125, 1};
    physics::normalize(up);
    Q4 back;
    turnAbout(back, 1, -0.75), turnAbout(back, 2, 1);
    add({up.x * reach, up.y * reach, up.z * reach}, {}, back, 0.15f);
    Q4 down;
    turnAbout(down, 1, 0.75);
    add({0.5 * reach, f32(side * 0.0625) * reach, -0.0625 * reach}, down, down, 0.375f);
    world.after(0.15f, {soundTheHorn, car.get(), 0});
}

// ---- Throwing

const physics::Frame* Figure::hand(size_t which) const {
    const physics::Frame* at = frame ? frame->body : nullptr;
    const bool later = world.setup.rules.overdrive();
    if (later) {
        // HD 0x2cc274, PS2 0x1e7610. Only direct children of the
        // planner's frame count. The sprung seat puts the driver deeper.
        if (!planner || !planner->frame || !planner->frame->body) return nullptr;
        const auto* base = planner->frame->body;
        const bool xbox = pack()->shared->data.layout == pita::Layout::Xbox;
        const auto driver = std::find_if(base->children.begin(), base->children.end(), [&](const physics::Frame* child) {
            return xbox ? child == at : child->body->tag == 7;
        });
        at = driver == base->children.end() ? base : *driver;
    }
    // HD 0x2cc2cc keeps the last frame when the branch ends early.
    for (const size_t child : {which, size_t{0}, size_t{0}}) {
        if (!at || child >= at->children.size()) return later ? at : nullptr;
        at = at->children[child];
    }
    return at;
}

void Figure::throwing(size_t which, const Q4& way) {
    beginSequence();
    const double side = which ? 1.0 : -1.0, reach = nature().reach;
    if (world.setup.rules.overdrive()) {
        // HD 0x9bbf0, PS2 0x2a4670. The two directions are in the requested
        // body axes, before the sequence blends the body with its ordinary lean.
        for (bool back : {true, false}) {
            auto& part = sequence->parts.emplace_back();
            part.until = back ? 0.15f : 0.5f;
            auto& goal = part.pose;
            goal.head.turn = goal.body.turn = way;
            goal.body.weight = 0.875;
            turnAbout(goal.body.turn, 1, back ? -1 : 1);
            if (back) turnAbout(goal.body.turn, 2, side);
            auto& elbows = part.elbows.emplace();
            const auto arm = [&](size_t i, V3 local, float bend) {
                goal.hands[i].place = rotate(goal.body.turn, local);
                elbows[i] = bend;
            };
            if (back) {
                arm(which, {-0.25, side * 0.25, 0.625}, 0.75f);
                arm(1 - which, {1, -side * 0.25, 0.25}, 1.5f);
            } else {
                arm(which, {0.625, side * 0.0625, 0.875}, 0);
                arm(1 - which, {-0.75, -side * 0.25, -0.75}, 0);
            }
        }
        return;
    }
    const auto add = [&](V3 to, float until, float damping, const Q4& body, bool reachFirst) {
        Sequence::Part& part = sequence->parts.emplace_back();
        part.until = until;
        physics::normalize(to);
        PlaceGoal& h = part.pose.hands[which];
        h.place = reachFirst ? rotate(way, to * reach) : rotate(way, to) * reach;
        h.turn = along(h.place), h.fromRest = false;
        h.weight = 1.0;
        part.pose.body.turn = body, part.pose.body.fromRest = false;
        part.pose.head.weight = part.pose.body.weight = 0.375;
        for (PlaceGoal* goal : {&h, &part.pose.body}) goal->seconds = 0.1f, goal->damping = damping;
        part.pose.head.seconds = 0.1f, part.pose.head.damping = damping;
    };
    // Back over its head, then forwards with all its body
    Q4 back = way, forth = way;
    turnAbout(back, 1, -0.75), turnAbout(back, 2, side);
    add({-1, side * 0.125, 0.25}, 0.15f, 0.75f, back, true);
    turnAbout(forth, 1, 0.75);
    add({1, side * 0.0625, 0.25}, 0.375f, 0.5f, forth, false);
}

const Figure::Sequence::Part* Figure::playSequence() {
    if (!acts()) return nullptr;
    const f32 age = static_cast<double>(world.time()) - sequence->began;
    const auto part = std::find_if(sequence->parts.begin(), sequence->parts.end(), [&](const Sequence::Part& p) { return age < p.until; });
    if (part == sequence->parts.end()) return sequence.reset(), nullptr;
    if (part->elbows) return &*part;  // applied after the driving pose (PS2 0x292490)
    const auto take = [](auto& mine, const auto& its) {
        if (mine.weight <= its.weight) mine = its;
    };
    for (size_t i = 0; i < 2; i++) take(pose.hands[i], part->pose.hands[i]), take(pose.legs[i], part->pose.legs[i]);
    take(pose.body, part->pose.body);
    take(pose.head, part->pose.head);
    return &*part;
}

// ---- The step

void Figure::step() {
    if (!car || !planner || !frame || !frame->body || !frame->body->parent) return;
    const physics::Frame& own = *frame->body;
    const physics::Frame& seat = *own.parent;
    Pack& carPack = *seat.pack->owner;
    if (carPack.damage == 4) return;
    DriverCues& cues = car->pack()->notes.get<DriverCues>();

    if (carState != car->state()) {
        cues.bits |= DriverCues::kStateChanged;
        const auto slotOf = [](State state) -> uint8_t { return state == State::FromStop ? 5 : state == State::Turn ? 7 : state == State::Brake ? 6 : 0; };
        if (const uint8_t slotNow = slotOf(carState)) switchSlot(*pack(), slotNow, false);
        if (const uint8_t slotNow = slotOf(car->state())) switchSlot(*pack(), slotNow, true);
        carState = car->state();
    }
    if (world.setup.rules.overdrive()) {
        const bool sample = !((world.ticks() + id * 4) & 0x7f);
        planner->laterMood(cues.bits, sample, car->car.thrust + car->car.reverse, carState, planner->expression, planner->expressionLeft);
    }
    if (cues.bits) {
        if (!world.setup.rules.overdrive()) feel(cues);
        // Whoever is run into honks now and then
        if ((cues.bits & DriverCues::kMet) && !carPack.player && (world.gestures().next() & 7) == 0) cues.bits |= DriverCues::kHonks;
        if (cues.bits & DriverCues::kHonks) honk();
    }

    Moment now{*this, *car, *planner, cues, world, carPack, seat, own, *own.children[2], seat.children[0], own.joint->acceleration(),
               axesOf(seat.pose.turn), axesOf(own.pose.turn), nature().reach, {}, {}};
    const auto* part = act(now) ? playSequence() : nullptr;
    pushJoints(now, part);
    pose = {};
    cues.bits = 0;
    cues.who = {};
}

// ---- The rest

void Figure::show(world::Picture& picture) const {
    if (!frame->body || frame->body->children.size() < 3 || !(world.time() < fumesUntil)) return;
    picture.fumes.push_back({pack()->id, std::bit_cast<uint32_t>(fumesUntil), frame->body->pose.position, frame->body->children[2]->pose.position, fumesUntil - world.time()});
}

void Figure::drop() {
    looksAt = {};
    sequence.reset();
    car = {}, planner = {};
    Func::drop();
}

void Figure::state(world::StateHash& h) const {
    Func::state(h);
    h.add(static_cast<uint8_t>(carState));
    h.add(action), h.add(left), h.add(holds), h.add(animated);
    for (const uint8_t rest : rests) h.add(rest);
    h.add(quietUntil), h.add(phase.value()), h.add(height.value());
    h.add(looksAt), h.add(fumesUntil), h.add(turns);
    h.add(static_cast<uint32_t>(beganAt));
    h.add(sequence ? sequence->began : -1.0f);
}

}  // namespace rerun::funcs

namespace rerun::world {
using rerun::funcs::Figure;
RERUN_FUNC(dw_toon_controller_1, Figure::Shared, Figure);
}  // namespace rerun::world
