#include "funcs/planner.h"

#include <algorithm>
#include <cmath>

#include "funcs/switches.h"
#include "funcs/driving.h"
#include "physics/joints.h"
#include "physics/number.h"
#include "world/events.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::CarControl;
using physics::f32;
using physics::V3;
using world::Pack;

// Named variables of the original; the disc's files leave them as they are
constexpr float kConfidence = 6, kGreed = 4, kCompetitiveness = 4;  // `AIConfidence` 0x2b3938, `AIGreed` 0x2b393c, `AICompetitiveness` 0x2b3940

constexpr uint8_t kCar = 6, kPickup = 8, kTarget = 11;  // kinds of packs; 11 is shot at but nobody goes after it

uint8_t difficultyOf(const world::World& world, const Pack& car) {  // 0x192700
    for (size_t i = 0; i < world.players.size() && i < world.setup.players.size(); i++)
        if (world.players[i].car == &car) return static_cast<uint8_t>(world.setup.players[i].difficulty);
    return static_cast<uint8_t>(world.difficulty);
}

bool fairTarget(const Pack& pack) {
    const auto* note = pack.notes.find<FairTargetTime>();
    return (note ? note->until : 0.0f) < pack.world.time();
}

}  // namespace

double strengthOf(Pack& pack) {
    std::vector<Pack*> all;
    pack.rootPack()->allPacks(all);
    double sum = 0;
    for (const Pack* p : all) sum += p->shared->strength;
    return static_cast<float>(sum);
}

double worthOf(Pack& pack) {
    std::vector<Pack*> all;
    pack.rootPack()->allPacks(all);
    f32 sum;
    for (const Pack* p : all) {
        const auto* note = p->notes.find<PointValue>();
        sum = static_cast<double>(note ? note->points : 0.0f) + p->shared->worth + sum;
    }
    return sum;
}

void Planner::Shared::load(world::Fields& f) {
    competitive = f.number(0x34);
    greedy = f.number(0x38);
    confident = f.number(0x3c);
    grudge = f.number(0x40);
    loyal = f.number(0x44);
    aggressive = f.number(0x48);
    nearSighted = f.number(0x4c);
    sight = f.number(0x50);
    forgets = f.byte(0x54);
    onlyGrudges = f.byte(0x55);
    onlyPlayers = f.byte(0x57);
    onlyDriven = f.byte(0x58);
    onlyCars = f.byte(0x59);
}

// ---- What it notices

void Planner::runs(bool) {
    pack()->notes.get<FairTargetTime>().until = static_cast<float>(static_cast<double>(world.time()) + 4.0);
    ignored = {};
    aims = {};
    possible.clear();
    mood[2] = 0.25f;
}

void Planner::findCar() {
    prize = {};
    enemy = {};
    car = carOf(*pack());
    walker = car ? nullptr : walkerOf(*pack());
    pack()->driven = true;
    weapons.clear();
}
void Planner::packActive(bool active) {
    findCar();
    if (active) collectWeapons();
}
void Planner::linksChanged() {
    findCar();
    collectWeapons();
}

void Planner::collectWeapons() {
    std::vector<Pack*> all;
    pack()->allPacks(all);
    weapons.clear();
    for (const Pack* p : all)
        for (const world::Ref<Func>& func : p->funcs)
            if (auto* weapon = dynamic_cast<Weapon*>(func.get()); weapon && !weapon->asleep) weapons.emplace_back(weapon);
}

physics::Answer Planner::contact(const physics::Contact& contact) {
    const world::Ref<Pack> own = pack(), other = contact.other->pack->owner->rootPack();
    if (other->kind() == kPickup) return physics::Answer::Go;
    if (mayBeTarget(*other)) {
        if ((!world.setup.rules.overdrive() || world.eventDifficulty < 0.25f) &&
            worthOf(*other) <= 8.0 && !own->player && own->kind() == kCar) ignore(*other, 1);
        else blame(*other, 8);
        if (contact.speed > 8) {
            auto& cues = own->notes.get<world::DriverCues>();
            cues.who = other;
            cues.bits |= world::DriverCues::kMet;
        }
    } else if (other->shared->hazard) {
        if (contact.speed > 8) hazard = other.get();
    } else if (contact.speed > 32) {
        own->notes.get<world::DriverCues>().bits |= world::DriverCues::kHitHard;
    }
    return physics::Answer::Go;
}

void Planner::receive(const world::Message& message, const world::Delivery& delivery) {
    using world::DriverCues;
    if (message.kind == world::MessageKind::Spawn) {  // rtm_spawn (0x2b26ec), not rtm_spawned: so it hardly ever happens
        onlyPlayers = nature().onlyPlayers;
    } else if (message.kind == world::MessageKind::Damage) {
        const auto& damage = static_cast<const world::Damage&>(message);
        if (damage.newState != 0) {
            const world::Ref<Pack> own = pack(), by = damage.damager ? damage.damager->rootPack() : nullptr;
            if (!by) {
                own->notes.get<DriverCues>().bits |= DriverCues::kHurtByNobody;
            } else {
                enemy = by.get();
                blame(*by, 8);
                const uint32_t much = damage.newState == 5 || damage.newState == 3 ? 2 : 1;
                auto& its = by->notes.get<DriverCues>();
                its.who = own;
                its.bits = (its.bits & ~DriverCues::kHasHurt) | much << 2;
                auto& ours = own->notes.get<DriverCues>();
                ours.who = by;
                ours.bits = (ours.bits & ~DriverCues::kHurt) | much;
            }
            // The original takes one of three texts for its programmers
            if (damage.newState == 1 || damage.newState == 3) world.random.next();
        }
    } else if (message.kind == world::MessageKind::SetSwitch && static_cast<const world::SetSwitch&>(message).value == 0) {
        for (size_t i = 0; i < kTriggers; i++) pull(i, false);
    }
    Func::receive(message, delivery);
}

uint8_t Planner::blame(Pack& pack, uint8_t time) {
    time = std::max<uint8_t>(time, 1);
    Grudge* least = nullptr;
    uint8_t low = time;
    for (Grudge& g : grudges) {
        if (g.against == &pack) {
            const uint8_t before = g.left;
            g.left = std::max(before, time);
            return before;
        }
        if (g.left <= low) least = &g, low = g.left;
    }
    if (least) *least = {&pack, time};
    return 0;
}

void Planner::ignore(const Pack& pack, uint8_t time) {
    Ignored* place = &ignored[0];
    for (Ignored& i : ignored) {
        if (i.pack == pack.id) {
            place = &i;
            break;
        }
        if (i.left < place->left) place = &i;
    }
    *place = {pack.id, time};
}

void Planner::timePasses() {
    for (Grudge& g : grudges) {
        const bool there = g.against && g.against->active;
        if (nature().forgets ? g.left && (--g.left == 0 || !there) : !there) g = {};
    }
    for (Ignored& i : ignored)
        if (i.left && --i.left == 0) i.pack = 0;
}

// ---- What it wants

bool Planner::mayBeTarget(const Pack& other) const {
    const Shared& n = nature();
    if ((onlyPlayers && !other.player) || (n.onlyDriven && !other.driven) || (n.onlyCars && other.kind() != kCar)) return false;
    const Pack& own = *pack();
    // PS2 0x1d3960, HD 0x29f590: with a person in a car it is after cars alone, never sheep or runners
    if (world.setup.rules.overdrive() && own.player && own.kind() == kCar && other.kind() != kCar) return false;
    // PS2 0x170400: a computer has nothing against its own team (0, below the 0.5 that 0x1614b0 asks for). There a grudge can still bring it that far; here never
    if (world.setup.teams() && own.kind() == kCar && own.team && own.team == other.team) return false;
    return own.player || fairTarget(other);
}

void Planner::chooseTargets() {
    enum What : size_t { Enemy, Prize, Hazard };
    constexpr float kByDifficulty[] = {1, 4, 16};       // 0x282088: how much a player draws the computer's cars
    constexpr float kGrudge[] = {0.25f, 3};             // 0x282080: against the computer, against a player
    constexpr float kByHazard[] = {1, 3, 9};

    Pack& own = *pack();
    const Shared& n = nature();
    const bool later = world.setup.rules.overdrive() && !own.player;
    const float difficulty = world.eventDifficulty;
    const V3 from = frame->place().position;
    V3 ahead = physics::axisX(frame->place().turn);
    const f32 strength = strengthOf(own);
    const f32 perWay = static_cast<double>(n.nearSighted) * 0.001953125;
    if (!later && perWay < 3.0) ahead = {ahead.x * 0.875, ahead.y * 0.875, ahead.z * 0.875};
    else if (!later) ahead = {};
    const f32 greed = static_cast<double>(kGreed) * n.greedy;
    const f32 perPoint = static_cast<double>(kCompetitiveness) * n.competitive * greed;
    const f32 perSquare = perPoint * 0.5;
    const bool strong = !(strength < 6.0) || (later && own.kind() != kCar);
    // Xbox +50 has a different use. Of its planners only the loose
    // flag has shorter sight on the HD disc than cars and saws.
    const float sight = own.shared->data.layout == pita::Layout::Xbox ? (own.kind() == kPickup ? 64.0f : 8192.0f) : n.sight;

    std::array<Pack*, 3> best{};
    std::array<f32, 3> scores{-1.0, -1.0, -1.0};
    possible.clear();
    for (const world::Ref<Pack>& ref : world.active) {
        Pack& other = *ref;
        if (&other == &own) continue;
        const auto ignoring = [&] {
            return std::any_of(ignored.begin(), ignored.end(), [&](const Ignored& i) { return i.pack == other.id; });
        };
        const auto danger = other.shared->hazard;
        const bool dangerous = danger && danger < std::size(kByHazard);
        if (later) {
            // PS2 0x324388, HD 0x219618. The three lists overlap. A loose
            // flag is both driven and collectible, a launched sheep also a hazard.
            const bool target = other.driven && mayBeTarget(other);
            const bool pickup = other.kind() == kPickup && !other.hidden && fairTarget(other);
            if (target || other.kind() == kTarget) possible.push_back(ref);
            if (!target && !pickup && !dangerous) continue;
            if (ignoring()) continue;

            // HD 0x195110, PS2 0x1f0a10. Use the largest signed gap
            // along the three axes, then score distance to the root.
            const auto& box = other.body->extent;
            const auto gapOn = [&](int i) {
                const auto axis = static_cast<size_t>(i);
                return std::max(box.low[axis].value() - from[i].value(), from[i].value() - box.high[axis].value());
            };
            const float gap = std::max({gapOn(0), gapOn(1), gapOn(2)});
            const bool avoid = dangerous && gap < 48;
            if (!avoid && gap >= sight) continue;
            const auto consider = [&](What what, double score) {
                if (score > scores[what]) scores[what] = score, best[what] = &other;
            };
            const V3 delta = other.root().place().position - from;
            const double along = physics::dot(ahead, delta);
            const double distance = std::sqrt(physics::squared(delta)) - (along > 0 ? 0.75 : 4.0) * along;
            const double near = std::max(1.0 / 64, 1.0 - distance * n.nearSighted / 64);
            if (avoid && distance <= 64) consider(Hazard, near * kByHazard[danger]);
            if (gap >= sight) continue;
            if (pickup) {
                const double value = 64.0 * n.competitive * worthOf(other) + (strong ? 0.0 : greed * strengthOf(other)) +
                                     (prize == &other ? n.loyal : 0.0f);
                consider(Prize, near * value);
            }
            if (target) {
                double score = near;
                if (other.player) score *= driving::interpolate(difficulty, 1, 2.5f, 4);
                const auto grudge = std::find_if(grudges.begin(), grudges.end(), [&](const Grudge& g) { return g.against == &other; });
                if (grudge != grudges.end()) score *= 1.0 + grudge->left * n.grudge;
                else if (n.onlyGrudges) continue;
                if (!strong) score /= 256;
                const double points = worthOf(other);
                double worth = points * points;
                // HD 0x21993c, PS2 0x1614b0. Mode 0 (Flags) discounts
                // points without a carried prize and computer carriers.
                if (world.setup.flags()) {
                    std::vector<Pack*> parts;
                    other.rootPack()->allPacks(parts);
                    if (std::none_of(parts.begin(), parts.end(), [](const Pack* p) { return p->shared->worth > 0; })) worth /= 256;
                    if (!other.player) {
                        const double rest = std::max(0.0, 1.0 - difficulty);
                        worth *= (rest * rest) * (rest * rest);
                    }
                }
                score *= n.aggressive * (1.0 + worth * n.competitive * 8 + (enemy == &other ? n.loyal : 0.0f));
                consider(Enemy, score);
            }
            continue;
        }
        What what;
        if (other.kind() == kPickup && own.kind() != kPickup) {
            if (other.hidden || !fairTarget(other)) continue;
            what = Prize;
        } else if (mayBeTarget(other)) {
            possible.push_back(ref);
            what = Enemy;
        } else if (dangerous) {
            what = Hazard;
        } else {
            if (other.kind() == kTarget) possible.push_back(ref);
            continue;
        }
        if (ignoring()) continue;

        const V3& at = other.root().place().position;
        // What lies straight ahead, or behind, counts as nearer
        const double x = static_cast<double>(at.x) - from.x;
        const f32 y = static_cast<double>(at.y) - from.y, z = static_cast<double>(at.z) - from.z;
        const double along = std::abs(ahead.x * x + static_cast<double>(ahead.z) * z + static_cast<double>(ahead.y) * y);
        const f32 ax = ahead.x * along, ay = ahead.y * along, az = ahead.z * along;
        const f32 sx = x - ax, sz = static_cast<double>(z) - az;
        const double sy = static_cast<double>(y) - ay;
        double score = 1.0 - std::sqrt(sy * sy + static_cast<double>(sz) * sz + static_cast<double>(sx) * sx) * perWay;
        if (score < 0.125) score = 0.125;
        const f32 near = score;

        if (what == Hazard) {
            score *= kByHazard[danger];
        } else if (what == Prize) {
            const f32 weak = strengthOf(other) * (strong ? 0 : 1) * greed;
            score = (worthOf(other) * perPoint + weak + (prize == &other ? 1.0 : 0.0) * n.loyal) * near;
        } else {
            if (other.player) score = static_cast<double>(near) * kByDifficulty[difficultyOf(world, other)];
            const auto grudge = std::find_if(grudges.begin(), grudges.end(), [&](const Grudge& g) { return g.against == &other; });
            if (grudge != grudges.end()) score *= static_cast<double>(grudge->left) * kGrudge[other.player] * n.grudge + 1.0;
            else if (n.onlyGrudges) continue;
            const f32 so = strong ? score : score * 0.00048828125;
            const double worth = worthOf(other);
            score = ((enemy == &other ? 1.0 : 0.0) * n.loyal + worth * worth * perSquare + 1.0) * so * n.aggressive;
        }
        if (score > scores[what]) scores[what] = score, best[what] = &other;
    }
    enemy = best[Enemy], enemyScore = scores[Enemy];
    prize = best[Prize], prizeScore = scores[Prize];
    hazard = best[Hazard];

    if (enemy) {
        const f32 its = strengthOf(*enemy);
        superior = false;
        if (own.damage != 2) {
            const f32 gain = worthOf(*enemy) * perPoint + 1.0;
            superior = !(gain / (worthOf(own) + 1.0) * n.confident * kConfidence * strength < its);
        }
    }
    timePasses();
}

void Planner::laterMood(uint32_t bits, bool sample, double pedals, physics::CarState state, uint8_t& face, uint8_t& left) {
    using world::DriverCues;
    enum { Anger, Fear, Excitement, Joy };
    const auto goes = [](float& m, double to, double by) { m = static_cast<float>((to - m) * by + m); };
    if (sample) {
        // 0x1d2cf0: once in a second they go back to what its nature makes of them
        const Planner::Shared& n = nature();
        const auto by = [](float nature, double none, double two) { return none + std::clamp(nature * 0.5, 0.0, 1.0) * (two - none); };
        goes(mood[Anger], by(n.aggressive, 0, 0.5), by(n.aggressive, 3, 0.25) * 0.125);
        goes(mood[Fear], by(n.confident, 0.5, 0), by(n.confident, 0.5, 2) * 0.125);
        goes(mood[Joy], by(n.grudge, 0.5, 0), by(n.grudge, 0.25, 2) * 0.125);
        goes(mood[Excitement], triggers[0] || triggers[1] ? 1.0 : std::abs(pedals) >= 0.125 ? 0.25 : 0.0, 0.125);
        if (state == physics::CarState::Flight) goes(mood[Excitement], 1, 0.25), goes(mood[Fear], 1, 0.5);
        else if (state == physics::CarState::Gallop || state == physics::CarState::FromStop) goes(mood[Excitement], 1, 0.125);
        else if (state == physics::CarState::Brake) goes(mood[Fear], 1, 0.125);
        if (left) left--;
    }
    // 0x1ed010: what has happened to it
    const auto much = [bits](int shift) { return bits >> shift & 3; };
    const auto by = [](uint32_t n) { return n < 2 ? 0.5 : 1.0; };
    bool felt = true;
    if (const uint32_t n = much(2)) {
        goes(mood[Excitement], 1, by(n)), goes(mood[Joy], 1, by(n)), goes(mood[Anger], 1, by(n) * 0.5), goes(mood[Fear], 0, 0.5);
    } else if (const uint32_t hurt = much(0)) {
        goes(mood[Excitement], 1, by(hurt)), goes(mood[Anger], 1, by(hurt)), goes(mood[Fear], 1, by(hurt)), goes(mood[Joy], 0, 0.5);
    } else if (bits & DriverCues::kHurtByNobody) {
        goes(mood[Excitement], 1, 0.25), goes(mood[Anger], 1, 0.25), goes(mood[Fear], 1, 0.75), goes(mood[Joy], 0, 0.5);
    } else if (const uint32_t won = much(DriverCues::kPleasedShift)) {
        goes(mood[Joy], 1, by(won)), goes(mood[Excitement], 1, by(won) * 0.5);
    } else if (const uint32_t lost = much(DriverCues::kFellBackShift)) {
        goes(mood[Joy], 0, by(lost)), goes(mood[Excitement], 1, by(lost) * 0.5);
    } else if (bits & DriverCues::kMet) {
        goes(mood[Anger], 1, 0.5), goes(mood[Excitement], 1, 0.5), goes(mood[Joy], 0, 0.5);
    } else if (bits & DriverCues::kHitHard) {
        goes(mood[Anger], 1, 0.25), goes(mood[Joy], 0, 0.5);
    } else if (bits & DriverCues::kTook) {
        goes(mood[Excitement], 1, 0.625), goes(mood[Joy], 1, 0.625);
    } else if (bits & DriverCues::kTookFlag) {
        goes(mood[Excitement], 1, 0.875), goes(mood[Joy], 1, 0.875);
    } else {
        felt = false;
    }
    if (felt) left = 0;
    if (left) return;
    left = 6;
    const double anger = mood[Anger], fear = mood[Fear], excitement = mood[Excitement], joy = mood[Joy];
    const std::array<double, 5> wishes{anger - joy - 0.5, excitement * 0.5 + joy - anger - fear - 0.25, joy + anger - fear - 0.875, fear - joy - 0.625,
                                       0.25 - excitement - joy};
    f32 most;
    face = 0;
    for (size_t i = 0; i < wishes.size(); i++)
        if (most < wishes[i]) most = wishes[i], face = static_cast<uint8_t>(i + 1);
}

void Planner::feel() {
    constexpr float kMore = 0.125f, kLess = 0.875f;  // 0x2c0368: 0.5 / 4, 0x2c036c: the rest
    const auto rises = [](float& x, double to, double by) { x = static_cast<float>((to - x) * by + x); };
    const auto fades = [](float& x) { x = static_cast<float>(static_cast<double>(kLess) * x); };
    fades(mood[0]);
    fades(mood[1]);
    if (physics::squared(frame->speed().linear) > 8.0) rises(mood[2], 0.25, kMore);
    else fades(mood[2]);
    fades(mood[3]);
    if (triggers[0] || triggers[1]) rises(mood[2], 1, kMore);
    if (!car) return;
    using State = Car::State;
    switch (car->state()) {
        case State::Flight:
            rises(mood[2], 1, 0.5 * 0.25);
            rises(mood[1], 1, 0.5 * 0.5);
            break;
        case State::Gallop:
        case State::FromStop: rises(mood[2], 1, 0.5 * 0.125); break;
        case State::Brake: rises(mood[1], 1, 0.5 * 0.125); break;
        default: break;
    }
}

// ---- What it does

void Planner::pull(size_t trigger, bool on) {
    if (trigger >= kTriggers || triggers[trigger] == on) return;
    const world::Ref<Pack> own = pack();
    if (on) {
        const auto* flat = own->notes.find<world::IsFlattened>();
        if (own->damage == 4 || own->damage == 2 || (flat && flat->on)) {
            world::Frame& root = own->root();
            if (own->player) world.raise({39, own.get(), &root, {root.place(), root.speed()}, 0});
            return;
        }
    }
    triggers[trigger] = on;
    switchSlot(*own, static_cast<uint8_t>(trigger + 2), on);
}

void Planner::aim(bool shoots, bool faithful) {
    constexpr float kComputersReach[] = {0.25f, 0.75f, 1.5f};  // 0x281e84: against players
    aims = {};
    const world::Ref<Pack> own = pack();
    const bool later = world.setup.rules.overdrive() && !own->player;
    const float difficulty = world.eventDifficulty;
    f32 reach;
    if (!world.setup.rules.overdrive()) {
        reach = static_cast<double>(nature().aggressive) * 0.25 + (boss ? 1.0 : 0.0) + 1.0;
        if (car) reach = static_cast<double>(car->car.power) * car->car.power * reach;
    } else {
        const double base = 1.0 + nature().aggressive * 0.25;
        if (later) {
            const float q = driving::assisted(difficulty, car ? car->car.power.value() : 1.0f);
            reach = base * driving::interpolate(q, 0.1f, 1.7f, 2.5f);
        } else reach = base;
        // PS2 0x1b77f0, HD 0x280b40. Aiming reads both lists afresh.
        // A damage cue can change the enemy between two steering decisions.
        possible.clear();
        for (const auto& ref : world.active) {
            if (ref == own || !ref->shared->toyed || !mayBeTarget(*ref)) continue;
            if (own->player && own->team && own->team == ref->team) continue;
            possible.push_back(ref);
        }
        for (const auto& ref : world.active)
            if (ref->kind() == kTarget) possible.push_back(ref);
    }
    const float others = faithful && (!boss || later) ? 0.25f : 1.0f;
    const V3 from = frame->place().position;

    std::array<bool, 2> fire{};
    const std::vector<world::Weak<Weapon>> all = weapons;
    for (const world::Weak<Weapon>& weapon : all) {
        if (!weapon || weapon->slot < 2 || weapon->slot > 3) continue;
        const size_t which = weapon->slot - 2u;
        Pack* best = nullptr;
        f32 bestScore = 0;
        bool good = false;
        for (const world::Ref<Pack>& ref : possible) {
            if (!ref->active || (ref->kind() == kTarget && which != 0)) continue;
            const bool wanted = enemy == ref.get();
            f32 far = static_cast<double>(reach) * (wanted || ref->kind() == kTarget ? 1.0f : others);
            if (later && faithful && !wanted && ref->kind() != kTarget) continue;
            if (!later && ref->player && !own->player) far = static_cast<double>(far) * kComputersReach[static_cast<size_t>(world.difficulty)];
            const double score = weapon->score(ref.get(), wanted && faithful ? 1.0f : 0.0f, far);
            if (score <= bestScore) continue;
            bestScore = score;
            best = ref.get();
            if (which != 0 || boss || wanted || ref->kind() == kTarget) good = true;
        }
        aims[which] = best;
        if (!shoots) continue;
        if (later && good && best->player) {
            if (difficulty < 0.75f) {
                const world::Camera* camera = world.cameraOf(best);
                if (camera && !camera->sees(from, 96, world.cameraNearness(), 4)) good = false;  // HD 0x280dc0, PS2 0x1b77f0
            }
        } else if (good && best->player && !own->player) {
            const uint8_t playerLevel = difficultyOf(world, *best);
            if (playerLevel == 0 && enemy != best) good = false;
            if (playerLevel != 2 && worthOf(*best) < 14.0) {
                const world::Camera* camera = world.cameraOf(best);
                if (camera && !camera->sees(from, 96, world.cameraNearness())) good = false;  // it does not shoot from where that player cannot see it
            }
        }
        if (later) {
            fire[which] = good && (turn() & 0x7f);
        } else {
            if (good && (!weapon->acts() || !(turn() & 0x7f))) pull(which, false);
            pull(which, good);
        }
    }
    // HD 0x280ddc–0x280e60, PS2 0x1b77f0. Write both triggers after scoring.
    // Every fourth aiming pass leaves them up until the next pass.
    if (later && shoots)
        for (size_t i = 0; i < fire.size(); ++i) pull(i, fire[i]);
}

Pack* Planner::targetOf(int weapon) const {
    if (weapon < 2 || weapon > 3) return nullptr;
    Pack* target = aims[static_cast<size_t>(weapon - 2)].get();
    return target && target->active ? target : nullptr;
}

void Planner::drop() {
    grudges = {};
    enemy = {}, prize = {}, hazard = {};
    car = {}, walker = {};
    weapons.clear();
    possible.clear();
    aims = {};
    Func::drop();
}

void Planner::state(world::StateHash& h) const {
    Func::state(h);
    const auto add = [&](const Pack* p) { h.add(p ? p->id : 0u); };
    for (const bool t : triggers) h.add(t);
    for (const float m : mood) h.add(m);
    if (world.setup.rules.overdrive() && car) h.add(expression), h.add(expressionLeft);
    for (const Grudge& g : grudges) add(g.against.get()), h.add(g.left);
    for (const Ignored& i : ignored) h.add(i.pack), h.add(i.left);
    add(enemy.get()), add(prize.get()), add(hazard.get());
    h.add(enemyScore), h.add(prizeScore);
    h.add(superior), h.add(onlyPlayers), h.add(boss);
    for (const auto& p : aims) add(p.get());
    h.add(car);
}

bool throwUpright(world::Frame& root, bool stops) {
    world::World& world = root.world;
    const V3 up = world.up(), speed = root.speed().linear;
    const f32 rises = static_cast<double>(speed.y) * up.y + static_cast<double>(speed.z) * up.z + static_cast<double>(up.x) * speed.x;
    if (!(rises < 3.0)) return false;
    V3 turn;
    const f32 angle = physics::turnBetween(physics::axisZ(root.place().turn), up, turn);
    // It is to have lost its speed upwards after this step, and to rise as fast as it falls in a second; and to turn half the way in a second,
    // with half a turn a second more, one way and the other
    const double back = -static_cast<double>(rises);
    const V3 pull = world.gravity();
    physics::Motion push{{up.x * back - pull.x, static_cast<double>(f32(up.y * back)) - pull.y, static_cast<double>(f32(up.z * back)) - pull.z}, {}};
    if (stops) {
        push.linear.x = static_cast<double>(push.linear.x) - speed.x;
        push.linear.y = static_cast<double>(push.linear.y) - speed.y;
    }
    double part = 0.5;
    if (angle > 0.0625) {
        part = static_cast<double>(3.14159274f) / angle;
        part = world.ticks() & 0x20 ? 0.5 - part : part + 0.5;
    }
    const V3& now = root.speed().angular;
    const f32 x = turn.x * part, z = turn.z * part;
    const f32 toX = static_cast<double>(x) - now.x, toY = turn.y * part - now.y;
    constexpr double kRate = physics::kStepRate;
    push.linear = {push.linear.x * kRate, push.linear.y * kRate, push.linear.z * kRate};
    push.angular = {toX * kRate, toY * kRate, (static_cast<double>(z) - now.z) * kRate};
    physics::pushInWorld(*root.body, push, 5);
    if (Car* car = carOf(*root.pack))
        car->takeOver(2, 2, CarControl::kDisableDriving | CarControl::kDisableStickiness | CarControl::kDisableFlightStabilizer | CarControl::kEndsOnGround);
    return true;
}

Planner* plannerOf(Pack& pack) {
    // In the order of Pack::allPacks
    const auto look = [](const auto& self, const Pack& p) -> Planner* {
        for (const world::Ref<world::Func>& func : p.funcs)
            if (func->sought == world::Func::Sought::Planner && !func->switchedOff) return static_cast<Planner*>(func.get());
        for (const world::Ref<Pack>& child : p.children)
            if (Planner* found = self(self, *child)) return found;
        return nullptr;
    };
    return look(look, *pack.rootPack());
}

}  // namespace rerun::funcs
