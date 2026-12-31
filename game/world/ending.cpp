#include "world/ending.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>

#include "funcs/figure.h"
#include "match/match.h"
#include "sim_rate.h"
#include "world/world.h"

namespace rerun::world {

Ending::Ending(const World& world, std::optional<size_t> from) : world_(world), from_(from) {
    if (world.result.winner) lookAt(*world.result.winner);
}

void Ending::lookAt(size_t standing) {
    const WinController* controller = findWinController(world_);
    if (!controller || standing >= world_.matchCars.size() || (camera_ && shown_ == standing)) return;
    shown_ = standing;
    Pack& car = *world_.matchCars[standing];
    const bool original = !from_ && controller->scene.winner == &car && controller->scene.shown;
    scene_ = original ? controller->scene : controller->around(car, from_);
    if (!camera_) camera_.emplace(world_, scene_, from_);
}

void Ending::showOf(size_t standing) { lookAt(standing); }

void Ending::standAgain(World& world, size_t standing) {
    Pack& car = *world.matchCars.at(standing);
    if (car.active || car.withdrawn) return;
    physics::Pose place = car.placeToComeBack(true);
    if (const auto ground = world.groundBelow(place, &car)) place.position = ground->position;
    car.restore(place);
}

void Ending::step(Picture& picture, bool atTable) {
    if (!camera_) return;
    if (std::exchange(stands_, true)) picture.stand(), stood_++;
    camera_->step(static_cast<float>(stood_) / kStepsPerSecond, atTable);
    SeenEnd& end = picture.end.emplace();
    end.camera = camera_->seen(), end.steps = stood_, end.later = world_.setup.rules.overdrive();
    fill(picture, end);
}

// The order of the cars is that of the original's rankings; with flags the winner, then by their number whoever is on the road
void Ending::fill(const Picture& picture, SeenEnd& end) const {
    const auto row = [&](const Pack& car, int32_t score) {
        SeenEnd::Row out{&car.shared->data, score, -1, world_.setup.teams() ? car.team : uint8_t{0}};
        for (size_t i = 0; i < world_.matchCars.size(); i++)
            if (world_.matchCars[i].get() == &car) out.standing = i;
        for (size_t i = 0; i < world_.players.size(); i++)
            if (world_.players[i].car == &car) out.player = static_cast<int32_t>(i);
        return out;
    };
    const auto carOf = [&](uint32_t identity) -> const Pack* {
        for (const auto& car : world_.matchCars)
            if (car->id == identity) return car.get();
        return nullptr;
    };
    const Pack* winner = world_.result.winner ? world_.matchCars[*world_.result.winner].get() : nullptr;
    const Pack* first = nullptr;
    if (shown_) end.winner = row(*world_.matchCars[*shown_], 0);
    const auto add = [&](const Pack* car, int32_t score) {
        if (!car) return;
        if (!first) first = car;
        end.table.push_back(row(*car, score));
    };
    for (const World::WeaponPoints& w : world_.weaponPoints)
        if (!w.picture.empty()) end.weapons.push_back({w.picture, w.points});
    std::ranges::stable_sort(end.weapons, std::greater(), &SeenEnd::Weapon::points);
    if (end.weapons.size() > 7) end.weapons.resize(7);  // HD 0x2483a4
    const match::Rules& rules = world_.setup.rules;
    if (world_.setup.mode != pita::GameMode::Flags || rules.overdrive()) {
        // The winner has begun one lap more than there are
        const int most = world_.setup.mode == pita::GameMode::Race && rules.overdrive() ? rules.lapsToWin : std::numeric_limits<int>::max();
        std::vector<SeenScore> ranking = picture.ranking;
        if (world_.setup.teams()) {
            const uint8_t won = world_.result.winningTeam();
            const auto worth = [&](uint8_t team) { return std::pair(team == won, world_.result.teamScore(team)); };
            std::stable_sort(ranking.begin(), ranking.end(), [&](const SeenScore& a, const SeenScore& b) {
                if (a.team == b.team) return a.score != b.score ? a.score > b.score : a.racer > b.racer;
                return worth(a.team) != worth(b.team) ? worth(a.team) > worth(b.team) : a.team < b.team;
            });
        }
        for (const SeenScore& score : ranking) add(carOf(score.car), std::min(score.score, most));
    } else {
        // All flags, unless he is the last one left (match_time.h)
        add(winner, winner && world_.clock.sudden() ? std::min(world_.result.standings[*world_.result.winner].score, 4) : 4);
        for (int flags = 4; flags >= 0; flags--)
            for (const SeenCar& car : picture.cars)
                if (car.flags == flags && carOf(car.identity) != winner) add(carOf(car.identity), flags);
    }
    for (const auto& car : world_.matchCars) end.cars.push_back(&car->shared->data);
    if (shown_ != world_.result.winner) first = world_.matchCars[*shown_].get();
    if (const funcs::Figure* driver = first ? funcs::figureOn(*first) : nullptr) end.voice = driver->nature().character;
}

}  // namespace rerun::world
