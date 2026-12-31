// The computer drives a car: chooses whom it is after and what to do about it, then steers there.
#include <algorithm>
#include <cmath>

#include "funcs/ai.h"
#include "funcs/driving.h"
#include "physics/number.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

static constexpr float kHurry[] = {0.75f, 1, 1.25f};  // 0x281e90: by difficulty
static constexpr float kRunnerSpeed = 14;

using physics::f32;
using physics::V3;
using world::Pack;

void State::Shared::load(world::Fields& f) {
    time = f.number(0x34);
    keeps = f.number(0x38), fades = f.number(0x3c);
    weight = f.number(0x40);
    speed = f.number(0x44);
}

void State::load(world::Fields& f) {
    begins = f.messages(0x14);
    ends = f.messages(0x18);
}

void State::state(world::StateHash& h) const {
    Func::state(h);
    h.add(score), h.add(excluded), h.add(wait), h.add(toward_);
}

void Ai::Shared::load(world::Fields& f) {
    Planner::Shared::load(f);
    skill = f.number(0x5c);
}

void Ai::load(world::Fields& f) {
    whenGone = f.messages(0x94);
    whenEnemy = f.messages(0x9c);
    whenNoEnemy = f.messages(0xa0);
}

// ---- What it notices

void Ai::packActive(bool active) {
    nextChoice = 0;
    if (!active) {
        const world::Ref<Ai> self = this;
        send(whenGone, frame.get());
        whenGone.clear();
    }
    Planner::packActive(active);
}

void Ai::linksChanged() {
    nextChoice = 0;
    Planner::linksChanged();
}

physics::Answer Ai::contact(const physics::Contact& contact) {
    if (walker && physics::dot(contact.normal, physics::axisX(frame->place().turn)) < -0.5) against += contact.normal;  // PS2 0x162730
    if (!(turn() & 0x7f)) {
        const V3 ahead = physics::axisX(frame->place().turn);
        // Ran into something: now and then it backs up at once, for up to a second
        if (contact.normal.z * ahead.z + contact.normal.y * ahead.y + ahead.x * contact.normal.x < 0)
            back = static_cast<int8_t>(std::llrint(static_cast<double>(world.random.next()) * -0.0018311106f));
    }
    return Planner::contact(contact);
}

void Ai::receive(const world::Message& message, const world::Delivery& delivery) {
    if (message.kind != world::MessageKind::AttackObject) return Planner::receive(message, delivery);
    Pack* const whom = delivery.from ? delivery.from->pack.get() : nullptr;
    if (!whom || !whom->active || !pack()->active) return;
    const int32_t value = static_cast<const world::AttackObject&>(message).value;
    if (!(enemy == whom)) nextChoice = 0;
    if (value > 0) {
        blame(*whom, static_cast<uint8_t>(value));
    } else if (value == 0) {
        for (Grudge& g : grudges)  // 0x1c2100
            if (g.against == whom) g = {};
    }
}

void Ai::giveUp(const Pack& pack, uint8_t time) {
    ignore(pack, time);
    nextChoice = 0;
}

// ---- What it wants

void Ai::change(State* to) {
    if (!(current == to)) {
        if (current) current->send(current->ends, current->frame.get());  // vtable +2c
        current = to;
        if (current) current->send(current->begins, current->frame.get());  // vtable +28
    }
    nextChoice = static_cast<float>(static_cast<double>(world.time()) + (current ? current->data().time : 1.0f));
}

void Ai::chooseState() {
    State* best = nullptr;
    // PS2 0x161eb0, HD 0x21a8b0. Cars and walkers both carry
    // part of each state's score into the next choice.
    const bool remember = walker || world.setup.rules.overdrive();
    f32 most = world.setup.rules.overdrive() ? 0.0f : -3.4028235e38f;
    for (const world::Ref<Func>& func : pack()->funcs) {
        auto* state = dynamic_cast<State*>(func.get());
        if (!state || !state->acts()) continue;
        state->score = remember ? state->score * (current == state ? state->data().keeps : state->data().fades) : 0;
        state->judge(*this);
        if (state->excluded) {
            if (remember) state->score = 0;
            continue;
        }
        const double score = ((current == state ? 1.0 : 0.0) * nature().loyal + 1.0) * state->score;
        if (score > most) most = score, best = state;
    }
    change(best);
    if (enemy && !hadEnemy) {
        hadEnemy = true;
        send(whenEnemy, &enemy->root());
    }
    if (!enemy && hadEnemy) {
        hadEnemy = false;
        send(whenNoEnemy, frame.get());
    }
}

// ---- What it does

void Ai::step() {
    if (walker) return walk();
    const world::Ref<Pack> own = pack();
    const world::Frame& root = own->root();
    const bool later = world.setup.rules.overdrive();
    // PS2 1b7f00 runs a car every other step, a runner every fourth.
    if (later && (turn() & (own->kind() == 6 ? 7u : 15u))) return;
    if (later && lost(*own)) return;
    if (!(world.time() < nextChoice)) {
        chooseTargets();
        chooseState();
    }
    if (!later && !(turn() & 0x7f)) feel();
    if (!car || !car->acts()) return;

    const physics::Axes axes = physics::axesOf(root.place().turn);
    V3 heading = axes[0];
    physics::normalizeFlat(heading);
    const V3& speed = root.speed().linear;
    Order o{*own, *this, root.place().position, axes, speed.y * heading.y + heading.x * speed.x, {}, {}, {}, {}};

    const double skill = this->skill();
    if (car->headlong) o.limit = -2;
    else if (std::abs(o.speed) <= 1.0 || !(turn() & 0x7f)) o.limit = later ? -0.25 : 0.0;
    else if (later) o.limit = skill * 0.375 - 0.5;
    else o.limit = skill * 0.5 - 0.5;

    if (enemy && !enemy->active) nextChoice = 0, enemy = {};
    if (enemy) {
        o.target = enemy->root().place().position;
    } else {
        const double way = o.speed >= 0.0 ? 1.0 : -1.0;
        const V3 d{axes[0].x * way, axes[0].y * way, axes[0].z * way};
        o.target = d + o.from;
    }
    o.goal = o.target;
    if (later) {
        if (current && current->acts()) {
            const float q = driving::assisted(world.eventDifficulty, car->car.power.value());
            // The Xbox stores a flag at +44. Later car states have a speed scale there.
            const float pace = own->shared->data.layout == pita::Layout::Xbox ? 1.0f : current->data().speed;
            o.wanted = car->car.data.topSpeed * driving::interpolate(q, 0.8f, 1.5f, 2.5f) * pace;
            current->drive(o);
        } else if (current) nextChoice = 0;
        if (!(turn() & 0x1f)) {
            // HD 28190c releases all three triggers during the wait after a hit.
            const float wait = 4 * (1 - world.eventDifficulty);
            if (own->lastDamage && world.time() < own->lastDamage->when + wait) {
                for (size_t i = 0; i < kTriggers; ++i) pull(i, false);
            } else aim(true, true);
        }
        if (car) drive(o);
        return;
    }
    if (!(turn() & (world.difficulty == match::Difficulty::ToonTraining ? 0x1f : 7))) aim(true, true);
    if (!car) return;
    if (current) {
        o.wanted = car->car.power * kHurry[static_cast<size_t>(world.difficulty)] * car->car.data.topSpeed;
        current->drive(o);
    }
    drive(o);
}

// The Xbox's runner is a car of 128 with nothing to be seen but its driver (rtf_car in dwMeganRunner, top speed 14), as fast for all drivers. The
// later one walks as fast as its legs are long
bool Ai::runsAsCar() const { return !world.setup.rules.overdrive() && walker && pack()->kind() == 10; }

void Ai::dares() {
    float& fear = mood[1];
    superior = true;
    if (enemy) {
        // Three knots, at 0, 0.5 and 1
        const auto by = [](double x, double low, double middle, double high) {
            const double a = std::min(x * 2.0, 1.0), b = std::max((x - 0.5) * 2.0, 0.0);
            return (1.0 - a) * low + (a - b) * middle + b * high;
        };
        const double sure = nature().confident * (pack()->life * 0.5 + 0.5);
        superior = strengthOf(*pack()) / (strengthOf(*enemy) + 0.125) * sure * sure * 16.0 * by(fear, 3, 1, 0.333) * by(mood[3], 0.5, 1, 2) >= 1.0;
    }
    fear = static_cast<float>(((superior ? 0.0 : 1.0) - fear) * 0.5 + fear);
}

// PS2 1b7f00 counts 240 consecutive samples over 16 outside the road.
// 181f10 gives the same terminal damage to a car or a runner.
bool Ai::lost(Pack& own) {
    const auto& root = own.root();
    bool far;
    if (world.setup.rules.overdrive()) far = navigation.locate(own) > 16;
    else {
        const world::Way& way = world::wayOf(own);
        far = way.path && physics::squared(way.path->curve().place(way.part.value()) - root.place().position) > 16.0 * 16.0;
    }
    if (!far || root.body->priority) strays = 0;
    else if (++strays >= 0xf0) {
        strays = 0;
        world.raise({14, &own, &own.root(), {{own.middle(), {}}, root.speed(), nullptr, nullptr}, 0});
        own.setDamage(5);
        return true;
    }
    return false;
}

// PS2 0x1b7f00, for what is no car. Three steps in four it goes on as it did
void Ai::walk() {
    if (turn() & 0xf) return;
    const world::Ref<Pack> own = pack();
    const world::Frame& root = own->root();
    const V3 from = root.place().position;
    if (lost(*own)) return;
    if (!(world.time() < nextChoice)) {
        chooseTargets();
        dares();
        chooseState();
    }
    if (!walker || !walker->acts()) return;

    const physics::Axes axes = physics::axesOf(root.place().turn);
    V3 heading = axes[0];
    physics::normalizeFlat(heading);
    const V3& speed = root.speed().linear;
    Order o{*own, *this, from, axes, speed.y * heading.y + heading.x * speed.x, {}, {}, {}, -2};
    if (enemy && !enemy->active) nextChoice = 0, enemy = {};
    o.target = o.goal = enemy ? enemy->root().place().position : from + axes[0] * (o.speed >= 0.0 ? 1.0 : -1.0);
    if (current) {
        const float pace = driving::interpolate(world.eventDifficulty, 0.8f, 1.5f, 2.5f);
        o.wanted = pace * current->data().speed * walker->nature().topSpeed;
        if (runsAsCar()) o.wanted = kRunnerSpeed * kHurry[static_cast<size_t>(world.difficulty)];
        current->drive(o);
    }
    if (!(turn() & 0x1f)) aim(true, true);
    if (walker) walk(o);
}

void Ai::walk(Order& o) {
    world::Frame& root = o.pack.root();
    Walker& to = *walker;
    if (!(turn() & 0x7f)) {
        const auto whole = [](double x) { return static_cast<int32_t>(x < 0 ? x - 0.5 : x + 0.5); };
        const std::array<int32_t, 3> now{whole(o.from.x), whole(o.from.y), whole(o.from.z)};
        if (now != cell || o.pack.life < 0.75f || o.wanted < 0.5 || root.body->priority) {
            cell = now, stuck = 0;
        } else if (++stuck > 12) {
            to.jump({}, 0.875, 0.5, true);
            stuck = 0;
        } else if (stuck >= 8) {
            back = -60;
        }
    }

    V3 d = o.goal - o.from;
    if (const double size = physics::squared(against); size != 0) {
        if (const double into = physics::dot(against, d); into < 0) d -= against * (into / size);
        against = {};
    }
    to.tilt = std::clamp((d.z + 3.0) * 0.125, -1.0, 1.0);
    to.reverse = 0;
    if (o.wanted == 0) {
        to.steer = to.thrust = 0;
        return;
    }
    physics::normalizeFlat(d);
    if (back < 0) {  // some way or other along the arena's axes
        back++;
        d = {};
        d[world.ticks() >> 8 & 1] = world.ticks() >> 8 & 2 ? 1.0 : -1.0;
    }
    V3 heading = o.axes[0];
    physics::normalizeFlat(heading);
    const double hurry = o.wanted / (runsAsCar() ? to.legSpeed() : to.nature().topSpeed);
    to.thrust = (d.y * heading.y + d.x * heading.x) * hurry;
    to.steer = -(d.x * heading.y - d.y * heading.x) * hurry;
}

float Ai::skill() const {
    const double skill = static_cast<const Shared&>(nature()).skill;
    return skill <= 0.5 ? 0.0f : skill >= 2.0 ? 1.0f : static_cast<float>((skill - 0.5) * 0.6666667f);
}

float Ai::clearance() const {
    // 361690 and 361698. Pull away from the edge when stuck.
    return (1.75f - 1.5f * skill()) * (stuck ? 8.0f : 1.0f);
}

void Ai::drive(Order& o) {
    world::Frame& root = o.pack.root();
    const double skill = this->skill();
    const f32 topSpeed = car->car.data.topSpeed;
    V3 heading = o.axes[0];
    physics::normalizeFlat(heading);

    const bool later = world.setup.rules.overdrive();
    if (later && !(turn() & 0x7f)) {
        const uint32_t now = driving::position(o.from);
        if (now != lastPosition || o.pack.life < 0.75f || o.wanted < 0.5 || (root.body && root.body->priority)) {
            lastPosition = now;
            stuck = 0;
        } else if (++stuck > 12) {
            car->throwOver({}, 0.875, 0.5, true);
            stuck = 0;
        } else if (stuck >= 8 && stuck <= 11) back = -60;
    } else if (!later && !(world.ticks() & 0x1f)) {
        // It gets nowhere, or lies on its side or roof
        const V3& v = root.speed().linear;
        if ((o.wanted > 2.0 && v.x * v.x + v.y * v.y + v.z * v.z < 4.0) || o.axes[2].z < 0.125) {
            stuck++;
            if (stuck > 0x19 && stuck < 0x28) {
                back = -60;
            } else if (stuck > 0x28) {
                throwUpright(root, false);
                stuck = 0;
            }
        } else {
            stuck = 0;
        }
    }

    physics::Car& to = car->car;
    const double dx = o.goal.x - o.from.x;
    const f32 dy = o.goal.y - o.from.y;
    const V3 there = physics::intoAxes(o.axes, {dx, dy, o.goal.z - o.from.z + 3.0});
    const double tilt = -physics::arcTangent(there.z, std::sqrt(there.y * there.y + there.x * there.x));
    to.tilt = later ? std::clamp((o.goal.z - o.from.z + 3) * 0.125, -1.0, 1.0) : std::clamp(tilt, -1.0, 1.0);

    V3 d{dx, dy, 0};
    physics::normalizeFlat(d);
    const double cosine = d.x * heading.x + d.y * heading.y, sine = heading.y * d.x - d.y * heading.x;
    f32 angle = physics::arcTangent(sine, cosine);
    if (later || !(world.ticks() & 7)) {
        if (back == 0) {
            if (!(cosine > o.limit)) back = -15;
        } else if (back < 0) {
            back = static_cast<int8_t>(back + (o.speed <= 0.0 ? 1 : 0) + (later ? (cosine > 0.875 ? 2 : 0) : (cosine > 0.675f ? 3 : 0)));
            if (back >= 0) back = 15;
        } else {
            back = static_cast<int8_t>(back - (o.speed >= 0.0 ? 1 : 0) - (cosine < -0.866f ? 2 : 0));
            if (back < 0) back = 0;
        }
    }

    if (o.speed >= 0.0) angle = -angle;
    f32 wanted = o.wanted;
    if (back < 0) wanted = -o.wanted;
    const double turn = (later ? 2.0 : (3.0 - 1.5) * skill + 1.5) * angle;
    const f32 steer = turn < -1.0 ? -1.0 : turn > 1.0 ? 1.0 : turn;
    const auto clamp = [](f32& x, f32 most) {
        if (std::abs(x) > most) x = x > 0.0 ? static_cast<double>(most) : -most;
    };
    if (later) {
        if (std::abs(steer) >= 0.875 && o.speed > topSpeed * 0.75) wanted = o.speed;
    } else if (const double much = std::abs(steer); much >= 0.5) clamp(wanted, (1.5 - (1.0 - skill) * much) * topSpeed);
    to.steer = steer;
    f32 push = ((0.5 - 0.125) * skill + 0.125) * (wanted - o.speed);
    if (!later && wanted > 4.0 && push < 0.0) push = 0;
    clamp(push, 1);
    to.thrust = push > 0.0 ? static_cast<double>(push) : 0.0;
    to.reverse = push > 0.0 ? 0.0 : -push;
}

void Ai::drop() {
    current = {};
    navigation = {};
    whenGone.clear(), whenEnemy.clear(), whenNoEnemy.clear();
    Planner::drop();
}

void Ai::state(world::StateHash& h) const {
    Planner::state(h);
    h.add(current), h.add(hadEnemy), h.add(stuck), h.add(static_cast<uint8_t>(back)), h.add(nextChoice);
    h.add(static_cast<uint32_t>(whenGone.size()));
    if (world.setup.rules.overdrive()) {
        h.add(lastPosition);
        navigation.state(h);
        if (!walker) h.add(strays);
    }
    if (!walker) return;
    h.add(against), h.add(strays);
    for (const int32_t c : cell) h.add(static_cast<uint32_t>(c));
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_ai, rerun::funcs::Ai::Shared, rerun::funcs::Ai);
}
