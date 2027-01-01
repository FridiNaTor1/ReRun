#include "funcs/coins.h"

#include <algorithm>
#include <array>
#include <numeric>

#include "funcs/moves.h"
#include "funcs/planner.h"
#include "io/text.h"
#include "physics/number.h"
#include "world/births.h"

namespace rerun::world::coins {
namespace {

using physics::V3;

struct Kind {
    int cents;
    const char* batch;
};
constexpr std::array<Kind, 3> kKinds{{{10, "rh_coinDime"}, {5, "rh_coinNickle"}, {1, "rh_coinPenny"}}};

// All ours
constexpr double kApart = 2.5;     // from the middle of the place; another round goes so much further out
constexpr double kAbove = 1.75;    // the ground: the middle of a car's body
constexpr double kDeepest = 64;    // so far below a place its ground is looked for
constexpr double kWall = 1.5;      // so far a coin keeps from one
constexpr float kLies = 16;        // seconds: a thrown coin that nobody has fetched by then goes back to a place
constexpr float kHangs = 60;       // so does one that nobody gets to, to another
constexpr int kAtOnce = 3;         // so many come back in one go

Ref<Pack> make(Func& controller, FlagSpawner& list, const Kind& kind, const physics::Pose& at, const physics::Motion& speed, Pack* loser, bool hangs) {
    World& world = controller.world;
    const Ref<Pack> coin = world.makeBatch(kind.batch);
    if (!coin) throw FormatError(std::string("there is no ") + kind.batch);
    auto* const loose = dynamic_cast<LooseFlag*>(coin->find("rh_flagRunner"));
    if (!loose) throw FormatError(std::string(kind.batch) + " is no coin");
    loose->spawner = &controller;
    loose->thrower = loser;
    loose->hangs = hangs;
    list.flags.emplace_back(coin.get());
    coin->setPlace(at);
    coin->setSpeed(speed);
    Births::record(controller.pack(), *coin, kind.batch);
    coin->activate();
    return coin;
}

// Beside a place and over its ground: the kinds stand a third of a circle apart
physics::Pose standAt(const Func& controller, const physics::Pose& place, size_t kind, int round) {
    physics::Space& space = *controller.world.space;
    const double angle = 6.283185307179586 / 3 * static_cast<double>(kind) + 1.0471975511965976 * round;
    const V3 out = physics::rotate(place.turn, {physics::cosine(angle), physics::sine(angle), 0.0});
    V3 at = place.position + V3{0, 0, 1};
    physics::RayHit hit;
    double far = kApart * (round + 1);
    physics::Ray level{at, out, far + kWall};
    level.onlyFixed = true;
    if (space.ray(level, hit)) far = std::max(0.0, hit.way.value() - kWall);
    at = at + out * far;
    physics::Ray down{at, {0, 0, -1}, kDeepest};
    down.onlyFixed = true;
    if (space.ray(down, hit)) at.z = hit.point.z + kAbove;
    return {at, place.turn};
}

int money(const World& world, const FlagSpawner& list) {
    int all = 0;
    for (const Weak<Pack>& coin : list.flags)
        if (coin && (coin->active || coin->shallBeActive))
            if (const auto* loose = dynamic_cast<const LooseFlag*>(coin->find("rh_flagRunner", false))) all += loose->cents;
    for (const Ref<Pack>& car : world.matchCars)
        if (const auto* carrier = dynamic_cast<const FlagCarrier*>(car->find("rh_flagHandler", false))) all += carrier->cents();
    return all;
}

}  // namespace

void count(World& world, Pack& car, int cents) {
    match::Standing* const own = world.standingOf(car);
    if (!own) return;
    own->score = cents;
    // Who has as much as another stays before or behind it. Two can share a place while a host's word about the others is on its way
    std::vector<size_t> order(world.result.standings.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const match::Standing &one = world.result.standings[a], &other = world.result.standings[b];
        return one.score != other.score ? one.score > other.score : one.place < other.place;
    });
    // PS2 0x201c70: the drivers see who passes whom, as in a race
    for (size_t now = 0; now < order.size(); now++) {
        match::Standing& s = world.result.standings[order[now]];
        const auto was = static_cast<size_t>(s.place);
        s.place = static_cast<int>(now);
        Pack& one = *world.matchCars[order[now]];
        one.notes.get<funcs::PointValue>().points = static_cast<float>(s.score);
        if (was == now) continue;
        auto& cues = one.notes.get<DriverCues>();
        if (was < now) {
            cues.bits |= DriverCues::kWasPassed;
            if (was < 2) cues.bits = (cues.bits & ~DriverCues::kFellBack) | (was == 0 ? 2u : 1u) << DriverCues::kFellBackShift;
            cues.who = world.matchCars[order[now - 1]];
        } else {
            cues.bits |= DriverCues::kHasPassed;
            if (now < 2) cues.bits = (cues.bits & ~DriverCues::kPleased) | (now == 0 ? 2u : 1u) << DriverCues::kPleasedShift;
            if (now + 1 < order.size()) cues.who = world.matchCars[order[now + 1]];
        }
    }
    if (cents >= world.setup.goal())
        if (WinController* winner = findWinController(world)) winner->won(world.setup.mode, car);
}

void layOut(Func& controller, FlagSpawner& list, const std::vector<Weak<Func>>& places) {
    std::vector<const Func*> all;
    for (const Weak<Func>& place : places)
        if (place) all.push_back(place.get());
    int left = kAtStart;
    for (size_t n = 0; left > 0 && !all.empty(); n++) {
        const size_t round = n / all.size();
        size_t kind = (n + round) % kKinds.size();
        while (kKinds[kind].cents > left) kind++;
        make(controller, list, kKinds[kind], standAt(controller, all[n % all.size()]->worldPlace(), kind, static_cast<int>(round / kKinds.size())), {}, nullptr, true);
        left -= kKinds[kind].cents;
    }
}

void throwOut(Func& controller, FlagSpawner& list, int cents, Pack& loser, const V3& from) {
    std::vector<const Kind*> out;
    for (const Kind& kind : kKinds)
        for (; cents >= kind.cents; cents -= kind.cents) out.push_back(&kind);
    const float part = 6.2831855f / static_cast<float>(out.size());
    const double step = controller.world.stepLength();
    // The original's gravity is 10, not 24: as high as its flags (0x713aa), or they would fly out of the arena
    const bool later = controller.world.setup.rules.overdrive();
    const double slow = later ? 4.0 : 6.0, up = later ? 24.0 : 10.0;
    for (size_t i = 0; i < out.size(); i++) {
        const double angle = static_cast<double>(part) * static_cast<double>(i), fast = i ? 28.0 : slow;
        physics::Motion speed;
        speed.linear = {physics::cosine(angle) * fast, physics::sine(angle) * fast, up};
        const Ref<Pack> coin = make(controller, list, *out[i], {from + speed.linear * step, {}}, speed, &loser, false);
        if (auto* loose = dynamic_cast<LooseFlag*>(coin->find("rh_flagRunner", false))) loose->thrown(from);
    }
}

void bringBack(Func& controller, FlagSpawner& list, const std::vector<Weak<Func>>& places, int cents) {
    World& world = controller.world;
    std::vector<const Func*> all;
    for (const Weak<Func>& place : places)
        if (place) all.push_back(place.get());
    if (all.empty()) return;
    const std::vector<Weak<Pack>> coins = list.flags;
    for (const Weak<Pack>& coin : coins) {
        if (!coin || !coin->active) continue;
        const auto* loose = dynamic_cast<const LooseFlag*>(coin->find("rh_flagRunner", false));
        if (loose && !loose->flies() && loose->liesFor() > (loose->hangs ? kHangs : kLies)) coin->deactivate();
    }
    std::erase_if(list.flags, [](const Weak<Pack>& coin) { return !coin || !(coin->active || coin->shallBeActive); });
    int missing = cents - money(world, list);
    for (int n = 0; n < kAtOnce && missing > 0; n++) {
        size_t kind = world.random.below(static_cast<uint32_t>(kKinds.size()));
        while (kKinds[kind].cents > missing) kind++;
        make(controller, list, kKinds[kind], standAt(controller, all[world.random.below(static_cast<uint32_t>(all.size()))]->worldPlace(), kind, 0), {}, nullptr, true);
        missing -= kKinds[kind].cents;
    }
}

Pack* received(Pack& source, std::string_view event, const physics::Pose& at, const physics::Motion& speed) {
    Func* const controller = source.find("rh_flagSpawnController", false);
    auto* const list = dynamic_cast<FlagSpawner*>(controller);
    if (!list) return nullptr;
    for (const Kind& kind : kKinds)
        if (sameText(kind.batch, event)) return make(*controller, *list, kind, at, speed, nullptr, speed.linear.x == 0 && speed.linear.y == 0 && speed.linear.z == 0).get();
    return nullptr;
}

}  // namespace rerun::world::coins
