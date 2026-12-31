#include "world/match_time.h"

#include <algorithm>
#include <map>
#include <tuple>

#include "funcs/match_parts.h"
#include "world/world.h"

namespace rerun::world {
namespace {

constexpr uint32_t kSecond = World::kStepsPerSecond;
constexpr uint32_t kStays = 2 * kSecond;  // so long a camera stays with a wreck before it goes on to somebody else
constexpr float kOnceMore = 3;            // seconds until those come back who have no delay of their own: that of a pack that names none

size_t numberOf(const World& world, const Pack* car) {
    size_t i = 0;
    while (i < world.matchCars.size() && world.matchCars[i].get() != car) i++;
    return i;
}

}  // namespace

void MatchTime::begin(const World& world) {
    *this = {};
    all_ = static_cast<uint32_t>(std::max(world.setup.rules.minutes, 0)) * 60 * kSecond;
}

std::optional<uint32_t> MatchTime::left() const {
    if (!all_) return {};
    return all_ - std::min(driven_, all_);
}

bool MatchTime::counts(const World& world, size_t car) const {
    return !world.matchCars[car]->withdrawn && !isOut(car);
}
size_t MatchTime::stillIn(const World& world) const {
    size_t count = 0;
    for (size_t i = 0; i < world.matchCars.size(); i++) count += counts(world, i);
    return count;
}

void MatchTime::step(World& world) {
    if (!all_ || world.opening) return;
    if (world.result.winner) {
        for (size_t i = 0; i < decided_.size(); i++) std::tie(world.result.standings[i].score, world.result.standings[i].gates) = decided_[i];
        return;
    }
    if (++driven_ < all_) return;
    if (!world.setup.flags() || world.setup.rules.overdrive()) return decide(world);
    lastOnes(world);
}

// The best by what this event counts. A race by the later rules counts laps, but whoever has gone through more gates is ahead
void MatchTime::decide(World& world) {
    WinController* const controller = findWinController(world);
    if (!controller) return;
    const auto& all = world.result.standings;
    const bool teams = world.setup.teams(), gates = world.setup.mode == pita::GameMode::Race && world.setup.rules.overdrive();
    struct Side {
        int score = 0;
        size_t best = 0;
    };
    std::map<int, Side> sides;  // by the team, or each for himself
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].gone) continue;
        const int own = gates ? all[i].gates : all[i].score;
        const auto [side, first] = sides.try_emplace(teams ? all[i].team : static_cast<int>(i), Side{0, i});
        side->second.score += own;
        if (!first && std::pair(all[i].racer, all[i].score) > std::pair(all[side->second.best].racer, all[side->second.best].score)) side->second.best = i;
    }
    if (teams && !gates)
        for (auto& [team, side] : sides) side.score = world.result.teamScore(static_cast<uint8_t>(team));  // with what those have brought who have left
    const Side* best = nullptr;
    bool equal = false;
    for (const auto& [_, side] : sides) {
        if (best && side.score < best->score) continue;
        equal = best && side.score == best->score;
        best = &side;
    }
    if (!best || equal) return;
    controller->won(world.setup.mode, *world.matchCars[best->best]);
    // The match goes on for a quarter of a second. Nobody gets past the winner in it
    for (const auto& standing : all) decided_.emplace_back(standing.score, standing.gates);
}

bool MatchTime::falls(const Pack& car, float delay) {
    if (!sudden_) return false;
    const size_t number = numberOf(car.world, &car);
    if (number >= out_.size()) return false;
    if (!out_[number]) out_[number] = 1, fallen_.emplace_back(number, delay);
    return true;
}

void MatchTime::leaves(const Pack& car) {
    if (sudden_) setOut(numberOf(car.world, &car), true);
}
bool MatchTime::isOut(const Pack& car) const { return isOut(numberOf(car.world, &car)); }

void MatchTime::lastOnes(World& world) {
    if (!sudden_) {  // whoever is wrecked now still comes back
        sudden_ = true;
        out_.assign(world.matchCars.size(), 0);
        onlookers_.assign(world.players.size(), {});
        if (auto* flags = dynamic_cast<FlagSpawner*>(findInWorld(world, "rh_flagSpawnController"))) flags->fourFlags(false);  // the arena's own warning
    }
    if (const size_t others = stillIn(world); others == 1) {
        for (size_t i = 0; i < world.matchCars.size(); i++)
            if (counts(world, i))
                if (WinController* controller = findWinController(world)) controller->won(world.setup.mode, *world.matchCars[i]);
    } else if (!others) {  // the last ones in one step: these once more. If they have left, all the others
        if (fallen_.empty())
            for (size_t i = 0; i < out_.size(); i++) fallen_.emplace_back(i, kOnceMore);
        for (const auto& [number, delay] : fallen_)
            if (Pack* car = world.matchCars[number].get(); !car->withdrawn) {
                out_[number] = 0;
                world.after(delay, {Pack::returnAfter, car, 0});
            }
    }
    fallen_.clear();
    for (size_t i = 0; i < world.players.size() && i < world.cameras.size(); i++) looksOn(world, i);
}

void MatchTime::looksOn(World& world, size_t player) {
    const Player& seat = world.players[player];
    Camera& camera = *world.cameras[player];
    Onlooker& one = onlookers_[player];
    const size_t own = numberOf(world, seat.car.get()), count = world.matchCars.size();
    if (own >= count) return;
    if (!out_[own]) {
        if (one.begun) camera.lookOn(*seat.car, {});
        one = {};
        return;
    }
    const auto there = [&](size_t i) { return !out_[i] && !world.matchCars[i]->withdrawn && world.matchCars[i]->active; };
    if (!one.begun && !one.next) one.next = driven_ + kStays;
    const float turn = match::PlayerInput::value(seat.input.turn);
    int by = 0;  // left is positive
    if (std::abs(turn) < 0.4f) one.turned = false;
    else if (std::abs(turn) > 0.6f && !std::exchange(one.turned, true) && !seat.away) by = turn > 0 ? -1 : 1;
    const size_t now = one.begun ? numberOf(world, camera.watched.get()) : own;
    if (one.begun && (now >= count || !there(now))) {
        if (!one.next) one.next = driven_ + kStays;
    } else if (one.begun) one.next = 0;
    if (!by && !(one.next && driven_ >= one.next)) return;
    size_t to = count;
    if (!by && !one.begun && seat.car->lastDamage && seat.car->lastDamage->by) {  // first whoever has done it
        const size_t other = numberOf(world, seat.car->lastDamage->by->rootPack());
        if (other < count && there(other)) to = other;
    }
    for (size_t k = 1, at = now < count ? now : own; to == count && k <= count; k++)
        if (const size_t next = by < 0 ? (at + count * 2 - k) % count : (at + k) % count; there(next)) to = next;
    if (to == count) return;  // they are all on their way back
    one.begun = true, one.next = 0;
    if (to != now) camera.lookOn(*world.matchCars[to], player);
}

void MatchTime::state(StateHash& hash) const {
    if (!all_) return;
    hash.add(driven_);
    if (!sudden_) return;
    for (const uint8_t out : out_) hash.add(out);
    for (const Onlooker& one : onlookers_) hash.add(one.next), hash.add(one.begun), hash.add(one.turned);
}

}  // namespace rerun::world
