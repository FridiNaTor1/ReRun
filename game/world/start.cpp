// The start of a match (0x1859c0): what the mode does without, who drives, and where each car stands.
// Both editions shuffle the markers. Overdrive also rolls for every marker on each choice.
#include <algorithm>
#include <array>
#include <limits>
#include <numbers>
#include <stdexcept>

#include "data/disc.h"
#include "data/flag_goals.h"
#include "funcs/ai.h"
#include "funcs/match_parts.h"
#include "funcs/player.h"
#include "funcs/wound.h"
#include "funcs/race_state.h"
#include "io/text.h"
#include "world/behaviours.h"
#include "world/demonstration.h"
#include "world/fields.h"
#include "world/match_grid.h"
#include "world/match_surfaces.h"
#include "world/opening.h"
#include "world/roads.h"
#include "world/world.h"

namespace rerun::world {
namespace {

constexpr uint8_t kCar = 6;

// Every arena of the Xbox disc says 10 (and its cars fall three times as fast as other things), every one of the later discs 24. The rules count, not the disc
const physics::V3 kGravity(0, 0, -10), kLaterGravity(0, 0, -24);

template <typename T>
bool holds(const std::vector<Ref<T>>& list, const T* item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}
template <typename T>
void takeOut(std::vector<Ref<T>>& list, const T* item) {
    if (const auto it = std::find(list.begin(), list.end(), item); it != list.end()) list.erase(it);
}

// All twelve later circles have the same plain radius-seven trigger.
// The DS2 bridge and SP2 blast door keep their own radii and priorities.
void matchTrigger(Pack& pack) {
    if (pack.shared->data.layout != pita::Layout::Xbox || pack.body->body->shapes.size() != 1) return;
    const auto* goal = dynamic_cast<const FlagGoal*>(pack.find("rh_flagSensor", false));
    if (!goal) return;
    auto shape = pack.body->body->shapes.front();
    if (shape.type != 0 || shape.material != 11) return;
    shape.type = 4;
    shape.flags = physics::Shape::kSolid | physics::Shape::kPlain;
    if (!goal->endsTheLevel()) {
        if (shape.kind != physics::ShapeKind::Point) return;
        const bool bridge = sameText(pack.shared->name(), "dwBridgeTrainFlagSensor") && shape.radius == 5;
        if (!bridge && !(sameText(pack.shared->name(), "cfBlastDoorSensor") && shape.radius == 50)) return;
        pack.world.space->reshape(*pack.root().body, {shape});
        const auto& p = pack.body->place.position;
        if (bridge && p.x == 157.875 && p.y == -28.5 && p.z == 4.21875)
            pack.setPlace({{157.84375, -28.53125, 4.21875}, pack.body->place.turn}, false);
        return;
    }
    if (pack.kind() != 0 || shape.radius != 4) return;
    if (shape.kind == physics::ShapeKind::Line && sameText(pack.shared->name(), "cfflagSensor1")) {
        shape.kind = physics::ShapeKind::Point;
        shape.points = {{}};
    } else if (shape.kind != physics::ShapeKind::Point ||
               (!sameText(pack.shared->name(), "rhflagSensor") && !sameText(pack.shared->name(), "dwflagSensor"))) return;
    shape.radius = 7;
    shape.priority = 211;
    pack.world.space->reshape(*pack.root().body, {shape});
    const auto& p = pack.body->place.position;
    for (const auto& move : kFlagTriggers)
        if (p.x == move.fromX && p.y == move.fromY && p.z == move.fromZ) {
            pack.setPlace({{move.x, move.y, move.z}, pack.body->place.turn}, false);
            break;
        }
}

// The later post is modelled along x and lies in the arena's file. The goal
// itself raises it, unless it stands already (PS2 0x1fe2c0).
void raisePost(Pack& pack) {
    if (pack.shared->data.layout == pita::Layout::Xbox) return;
    const auto* goal = dynamic_cast<const FlagGoal*>(pack.find("rh_flagSensor", false));
    if (!goal || !goal->endsTheLevel()) return;
    auto place = pack.body->place;
    if (physics::axisX(place.turn).z >= 0.625) return;
    place.turn = physics::multiply(place.turn, {std::numbers::sqrt2 / 2, 0, -std::numbers::sqrt2 / 2, 0});
    pack.setPlace(place, false);
}

// Move the artwork, the scoring trigger and the drivers' target together,
// before registering any of their shapes. Other sensors operate doors.
void placeCircle(Level& level) {
    for (const auto& pack : level.packs) matchTrigger(*pack), raisePost(*pack);
    for (const auto& move : kFlagGoalMoves) {
        const auto here = [&](const Ref<Pack>& pack) {
            const auto& at = pack->body->place.position;
            return at.x == move.fromX && at.y == move.fromY;
        };
        if (std::none_of(level.packs.begin(), level.packs.end(), [&](const Ref<Pack>& pack) {
                if (!here(pack)) return false;
                const auto* goal = dynamic_cast<const FlagGoal*>(pack->find("rh_flagSensor", false));
                return goal && goal->endsTheLevel();
            })) continue;
        // The later Flag Rally removal list clears the fountain at the new goal.
        std::erase_if(level.packs, [&](const Ref<Pack>& pack) {
            return std::any_of(move.omit.begin(), move.omit.end(), [&](std::string_view name) {
                return !name.empty() && pack->shared->name() == name;
            });
        });
        for (const Ref<Pack>& pack : level.packs) {
            if (!here(pack)) continue;
            pack->setPlace({{move.x, move.y, move.z}, pack->body->place.turn}, false);
        }
        return;
    }
}

// Later car batches have one planner. Its switch in the file does not
// say who drives this copy (e.g. Dominique and Flemming start off).
// Use its frame and planner fields for the player's controls too.
void assignDriver(Pack& car, bool player) {
    if (car.shared->data.layout == pita::Layout::Xbox) {
        if (!player || !car.world.setup.rules.overdrive()) return;
        // PS2 0x1b77f0, HD 0x2809f8. Both drivers use the same targeting
        // fields. The Xbox car has those values on its computer planner.
        const auto* ai = dynamic_cast<funcs::Ai*>(car.find("rtf_ai", false));
        auto* pad = dynamic_cast<funcs::PlayerFunc*>(car.find("rtf_player", false));
        if (ai && pad) {
            auto& settings = static_cast<funcs::Planner::Shared&>(*pad->shared);
            settings.aggressive = ai->nature().aggressive;
            settings.onlyCars = ai->nature().onlyCars;
            settings.onlyDriven = ai->nature().onlyDriven;
        }
        return;
    }
    Func* const ai = car.find("rtf_ai", false);
    if (!ai) return;
    ai->switchedOff = player;
    if (!player) return;
    if (Func* const pad = car.find("rtf_player", false)) {
        pad->switchedOff = false;
        return;
    }
    const Ref<funcs::Planner::Shared> settings = new funcs::Planner::Shared(car.world);
    settings->made = findFuncClass("rtf_player");
    settings->data = ai->shared->data;
    Fields fields(settings->data->values, car.shared->objects, "rtf_player");
    settings->loadCommon(fields);
    settings->load(fields);
    const Ref<funcs::PlayerFunc> pad = new funcs::PlayerFunc(car.world);
    pad->shared = settings;
    pad->frame = ai->frame;
    pad->slot = ai->slot;
    car.funcs.push_back(pad);
}

// The Xbox's batches come as a player drives them. An arena's own cars have these turned round
void giveToComputer(Pack& car) {
    if (car.shared->data.layout != pita::Layout::Xbox) return;
    for (const auto& func : car.funcs) {
        if (dynamic_cast<funcs::PlayerFunc*>(func.get())) func->switchedOff = true;
        else if (dynamic_cast<funcs::Ai*>(func.get()) || (dynamic_cast<funcs::State*>(func.get()) && !dynamic_cast<RaceDriver*>(func.get()))) func->switchedOff = false;
    }
}

// A driver that makes no room for a player of another character
bool isBoss(const Pack& car) {
    const Func* custom = car.find("dp_CustomCar", false);
    const pita::Value* boss = custom ? custom->shared->data->find("isBoss") : nullptr;
    return boss && std::get<bool>(boss->data);
}

// In the later arenas a marker replaces each preplaced car. The original
// seven starters, in level order, are the six regulars and the local boss.
// Numbers are character slots in both editions' menu lists.
std::array<size_t, match::kCarsAtLeast> startingGrid(std::string_view arena, pita::GameMode mode) {
    using enum pita::GameMode;
    if (arena == "ds1" && mode == Smacks) return {6, 3, 5, 2, 0, 4, 1};
    if (arena == "ds2") {
        if (mode == Flags) return {6, 1, 5, 2, 4, 3, 0};
        return {6, 1, 3, 5, 2, 4, 0};
    }
    if (arena == "jg1" && mode != Race) return {1, 3, 4, 5, 2, 7, 0};
    if (arena == "jg3" && mode != Race) return {1, 3, 4, 5, 2, 0, 7};
    if (arena == "tr2" && mode != Race) return {8, 1, 3, 5, 2, 4, 0};
    const size_t boss = arena.starts_with("ds") ? 6 : arena.starts_with("jg") ? 7 : arena.starts_with("tr") ? 8 : 9;
    return {boss, 1, 3, 4, 5, 2, 0};
}

// Arena 12 selects all four bosses first, then fills from the start of
// the menu list. PS2 0x113288–0x1133f0, HD Europe 0x320530–0x32067c.
std::vector<size_t> bossBashGrid(const match::MatchSetup& setup) {
    std::vector<size_t> slots;
    for (bool boss : {true, false}) {
        for (size_t id = 0; id < match::kCharacters.size(); ++id) {
            if (slots.size() + setup.players.size() >= setup.carsAtLeast()) return slots;
            if ((match::kCharacters[id].world >= 0) != boss) continue;
            if (std::ranges::none_of(setup.players, [id](const auto& player) { return player.character == id; }))
                slots.push_back(id);
        }
    }
    return slots;
}

// Ours, for teams: who comes as well when the arena's own seven are not enough. A boss of another area whom nobody drives, and which one is up to
// the match's number: dice of its own, for a match without teams throws none here
std::optional<match::CharacterId> guestBoss(const match::MatchSetup& setup, size_t characters, std::span<const match::CharacterId> there) {
    std::vector<match::CharacterId> free;
    for (match::CharacterId id = 0; id < std::min(characters, match::kCharacters.size()); ++id)
        if (match::kCharacters[id].world >= 0 && std::ranges::find(there, id) == there.end()) free.push_back(id);
    if (free.empty()) return std::nullopt;
    Random dice(setup.seed ^ 0x8ca75);
    dice.next();
    return free[dice.below(static_cast<uint32_t>(free.size()))];
}

}  // namespace

void World::start(const match::MatchSetup& match) {
    if (!loaded_) throw std::logic_error("no level is loaded");
    setup = match;
    matchSurfaces(materials, data_.materials, setup.rules.overdrive());
    lockedWeapons = setup.lockedWeapons;
    result = {}, wrecks.clear(), weaponPoints.clear(), bursts = {};
    random.set(setup.seed), gestures_.set(~setup.seed);
    restartClock();
    level = std::exchange(loaded_, {});
    level->gravity = setup.rules.overdrive() ? kLaterGravity : kGravity;
    space->setRoom(level->middle, level->half, level->gravity);
    space->setLaterRules(setup.rules.overdrive());
    const auto number = static_cast<size_t>(setup.mode);
    // In the later versions the last one moves into the gap of each that the mode does without. Only the order in which the things join
    // the physics follows that ("Who is asked first" in CORE.md): the start places are counted in the order of the file
    std::vector<const Pack*> joining;
    for (const Ref<Pack>& pack : level->packs) joining.push_back(pack.get());
    for (const Ref<Object>& gone : level->without[number])
        if (auto* pack = as<Pack>(gone.get())) {
            if (const auto at = std::ranges::find(joining, pack); at != joining.end()) *at = joining.back(), joining.pop_back();
            takeOut(level->packs, pack);
        }
    for (const Ref<Object>& silent : level->silent[number])
        if (auto* message = as<Message>(silent.get())) message->target = {};
    for (auto& list : level->without) list.clear();
    for (auto& list : level->silent) list.clear();

    players.clear();
    for (const match::Player& player : setup.players) {
        const std::string& name = data_.characters.at(player.character);
        players.push_back({makeBatch(name), {}, {}});
        if (!players.back().car) throw FormatError("there is no car " + name);
    }
    // HD 0x32028c takes the first slot's level for both driving and damage.
    difficulty = setup.rules.overdrive() && !setup.players.empty() ? setup.players.front().difficulty : match::difficultyOf(setup.players);
    eventDifficulty = funcs::eventDifficulty(difficulty);  // under the Xbox rules only the running targets of the later discs read it

    const std::vector<const Pack*> fixed = placeCars(joining);
    runLater();
    space->levelReady();
    placeAlong(*this, joinRoads(*this));
    addStarts(*this, setup.rules.overdrive() && (!setup.teams() || setup.unevenTeams) ? players.size() + setup.computers.size() : carsNearby().size());
    if (!setup.rules.overdrive()) placePlayers();

    clock.begin(*this);
    matchCars.clear();
    result.looksFound.resize(players.size());
    std::vector<std::pair<Pack*, match::Standing>> slots;
    for (Pack* car : carsNearby()) {
        match::Standing standing;
        for (size_t i = 0; i < data_.characters.size(); i++) {
            const pita::Level* own = batch(data_.characters[i]);
            if (!own || own->instances.front().pack != &car->shared->data) continue;
            standing.character = static_cast<match::CharacterId>(i);
            if (setup.rules.overdrive() && car->shared->data.layout == pita::Layout::Xbox) {
                // Later shared +4a in character order. The earlier packs have no such field.
                constexpr std::array<uint8_t, match::kCharacters.size()> scale{8, 5, 8, 8, 8, 5, 8, 7, 9, 6};
                if (i < scale.size()) car->shared->damageScale = scale[i];
            }
        }
        for (size_t i = 0; i < players.size(); i++)
            if (players[i].car == car) standing.player = standing.began = i;
        if (const auto at = std::ranges::find(fixed, static_cast<const Pack*>(car)); at != fixed.end())
            standing.computer = static_cast<size_t>(at - fixed.begin());
        slots.emplace_back(car, standing);
    }
    if (setup.rules.overdrive()) {
        // HD 0x320530, PAL 0x113288. Keep the pads and put the eligible
        // bosses first. Fill the remaining places in menu order.
        const auto order = [](const auto& slot) {
            const auto& s = slot.second;
            const bool boss = s.character < match::kCharacters.size() && match::kCharacters[s.character].world >= 0;
            return std::pair{s.player ? 0 : boss ? 1 : 2, s.player.value_or(s.character)};
        };
        std::stable_sort(slots.begin(), slots.end(), [&](const auto& a, const auto& b) { return order(a) < order(b); });
        const size_t count = std::max(setup.carsAtLeast(), players.size() + setup.computers.size());
        while (slots.size() > count) {
            takeOut(level->packs, slots.back().first);
            slots.pop_back();
        }
    }
    for (auto& [car, standing] : slots) {
        matchCars.emplace_back(car);
        standing.place = static_cast<int>(result.standings.size());
        result.standings.push_back(standing);
        if (setup.rules.overdrive()) {
            // PAL 0x1a6430. Install each slot before choosing its place.
            // Later slots have no car yet.
            // PS2 0x111660, 0x1a66b0. Team numbers start at one.
            car->team = static_cast<uint8_t>(matchCars.size());
            assignDriver(*car, standing.player.has_value());
            car->setPlace(car->placeToComeBack());
        }
    }
    if (setup.teams()) makeTeams(), placeTeams(), raiseTeamFlags();
    if (setup.rules.overdrive()) {
        // PS2 0x1a6430: slot by slot, whatever place each one takes. The
        // order of a contact pair decides which ram or shield acts first.
        for (const auto& car : matchCars) car->activate();
        runLater();
        placePlayers();
    }

    // The Xbox courses can send command 0 to race_rookie here. The
    // Overdrive controller already needs the slots when it receives it.
    if (!level->atStart.empty()) send(level->atStart, level.get(), players.empty() ? nullptr : &players.front().car->root());
    runLater();

    // 0x198af0, in the first step. The arena's own piece of music waits for the end of the opening's (atStart)
    after(0, {[](World& world, Object* own, int) {
                  MessageList& list = static_cast<Level*>(own)->atIntro;
                  for (const Ref<Message>& message : list) message->delay = 0, message->randomDelay = false;  // 0x17c550
                  if (!world.setup.opening) world.beat.stop();
                  world.send(list, nullptr, nullptr);
                  if (!world.setup.opening) return;
                  if (world.setup.demo) Demonstration::begin(world);
                  else Opening::begin(world);
              },
              level, 0});
    space->softBodies().endStep();  // as after every step: looking before the first one must not change anything
}

void World::startAlone() {
    if (!loaded_) throw std::logic_error("no level is loaded");
    restartClock();
    level = std::exchange(loaded_, {});
    space->setRoom(level->middle, level->half, level->gravity);
    space->setLaterRules(setup.rules.overdrive());
    space->levelReady();
    if (!level->atStart.empty()) send(level->atStart, level.get(), nullptr);
    runLater();
    space->softBodies().endStep();
}

// Every car of the level gives its place to the list; those that stand twice go, then those that players drive. Returns the cars of setup.computers
std::vector<const Pack*> World::placeCars(std::span<const Pack* const> joining) {
    std::vector<const Pack*> fixed;
    startPlaces.clear();
    for (auto it = level->packs.rbegin(); it != level->packs.rend(); ++it)
        if ((*it)->shared->data.layout != pita::Layout::Xbox && (*it)->find("rtf_spawn_point", false))
            startPlaces.push_back({(*it)->body->place, 0});
    const bool markers = !startPlaces.empty();
    const bool bossBash = markers && sameText(setup.level, "rh_sp4_arena");
    if (markers) {
        // The shared level carries the win and score controllers, HUD and impact handler.
        const std::string shared = "rtd\\dw_pil.drl";
        const auto bytes = data_.file(shared);
        if (!bytes) throw FormatError("missing " + shared);
        auto& file = batches_[shared];
        file = std::make_unique<pita::Level>(pita::readLevel(*bytes, data_.packs()));
        make(*file, level->packs);
        const auto name = lowerText(setup.level);
        if (setup.rules.computerCars && setup.computers.empty() && name.size() == 12 && name.ends_with("_arena")) {
            const auto add = [&](size_t slot) {
                const auto& batchName = data_.characters.at(slot);
                auto car = makeBatch(batchName);
                if (!car || car->kind() != kCar) throw FormatError("missing driver " + batchName);
                level->packs.push_back(car);
            };
            if (bossBash) {
                for (const size_t slot : bossBashGrid(setup)) add(slot);
            } else {
                for (const size_t slot : startingGrid(name.substr(3, 3), setup.mode)) add(slot);
            }
        }
    }
    std::vector<Pack*> cars, replaceable;
    const std::vector<Ref<Pack>> all = level->packs;
    for (auto it = all.rbegin(); it != all.rend(); ++it) {
        Pack* car = it->get();
        if (car->kind() != kCar) continue;
        if (!markers) startPlaces.push_back({car->body->place, 0});
        if (std::any_of(cars.begin(), cars.end(), [&](const Pack* other) { return other->shared == car->shared; })) {
            takeOut(level->packs, car);
            continue;
        }
        cars.push_back(car);
        if (!isBoss(*car)) replaceable.push_back(car);
    }
    matchGrid(*this, cars, *levelFile_);
    const auto places = static_cast<uint32_t>(startPlaces.size());
    for (uint32_t i = 0; i < places; i++) {
        const uint32_t other = random.below(places);
        if (other != i) std::swap(startPlaces[i], startPlaces[other]);
    }
    // Boss Bash filled just the empty seats. No car is displaced a second time.
    if (!bossBash) for (const Player& player : players) {
        Pack* out = nullptr;
        for (Pack* car : cars)
            if (car->shared == player.car->shared) out = car;
        if (!out && !setup.rules.overdrive() && !setup.teams() && !replaceable.empty()) out = replaceable[random.below(static_cast<uint32_t>(replaceable.size()))];
        if (!out) continue;
        std::erase(cars, out);
        std::erase(replaceable, out);
        takeOut(level->packs, out);
    }
    const auto bring = [&](match::CharacterId character) {
        const std::string& name = data_.characters.at(character);
        const Ref<Pack> car = makeBatch(name);
        if (!car || car->kind() != kCar) throw FormatError("missing driver " + name);
        giveToComputer(*car);
        waitForStart(*car, character, setup.rules.overdrive());
        level->packs.push_back(car);
        return car.get();
    };
    if (!setup.computers.empty()) {
        for (Pack* car : cars) takeOut(level->packs, car);
        for (const match::Computer& computer : setup.computers) fixed.push_back(bring(computer.character));
    } else if (setup.teams() && setup.rules.computerCars) {
        // By the Xbox's rules a player takes the place of any. With teams only who is too many goes, the boss last; the later rules see to that themselves
        const size_t most = setup.carsAtLeast() - std::min(setup.carsAtLeast(), players.size());
        while (!setup.rules.overdrive() && cars.size() > most) {
            Pack* out = replaceable.empty() ? cars.back() : replaceable[random.below(static_cast<uint32_t>(replaceable.size()))];
            std::erase(cars, out), std::erase(replaceable, out);
            takeOut(level->packs, out);
        }
        if (cars.size() < most) {
            std::vector<match::CharacterId> there;
            for (const match::Player& player : setup.players) there.push_back(player.character);
            for (match::CharacterId id = 0; id < data_.characters.size(); ++id) {
                const pita::Level* own = batch(data_.characters[id]);
                if (own && std::ranges::any_of(cars, [&](const Pack* car) { return &car->shared->data == own->instances.front().pack; })) there.push_back(id);
            }
            if (const auto guest = guestBoss(setup, data_.characters.size(), there)) bring(*guest);
        }
    }
    if (!setup.rules.computerCars)
        std::erase_if(level->packs, [](const Ref<Pack>& pack) { return pack->kind() == kCar; });

    if (setup.mode == pita::GameMode::Flags) {
        if (setup.coins()) removeCircle(*level);
        else if (setup.rules.overdrive()) placeCircle(*level);
        if (markers) giveFlagOrders(*level);
    } else if (markers && setup.mode == pita::GameMode::Race) {
        giveRaceOrders(*level);
    }
    std::vector<Ref<Pack>> rest = level->packs;
    if (setup.rules.overdrive())
        std::ranges::stable_sort(rest, {}, [&](const Ref<Pack>& pack) { return std::ranges::find(joining, pack.get()) - joining.begin(); });
    for (const Ref<Pack>& pack : rest) {
        if (pack->kind() == kCar) {
            if (setup.rules.overdrive()) continue;
            assignDriver(*pack, false);
            pack->setPlace(chooseStart().place);
        }
        pack->activate();
    }
    return fixed;
}

void World::placePlayers() {
    for (const Player& player : players) {
        if (!setup.rules.overdrive()) {
            assignDriver(*player.car, true);
            player.car->setPlace(player.car->placeToComeBack());  // 0x193c90
        }
        player.car->activate();
        runLater();
        player.car->player = true;
        cameras.push_back(Camera::behind(*this, *player.car));
        std::vector<Pack*> packs;
        player.car->allPacks(packs);
        for (const Pack* pack : packs)
            for (const Ref<Func>& func : pack->funcs)
                if (auto* driver = dynamic_cast<funcs::PlayerFunc*>(func.get())) {
                    driver->number = static_cast<size_t>(&player - players.data());
                    // Use the occupied slot to stagger aim consistently across editions.
                    // PS2 splitcheck has odd steps on pad one, even on pad two.
                    if (setup.rules.overdrive()) driver->turnOf = static_cast<uint32_t>(driver->number + 1);
                }
    }
}

// A change of driver keeps the same pack, attachments, standing, player
// number and camera. Even a wreck waiting for its return has both planners.
void World::changeDriver(match::DriverChange change) {
    using Change = match::DriverChange;
    using Switch = Func::Switch;
    auto& seat = players.at(change.player);
    Pack& car = *seat.car;
    const bool human = change.driver == Change::Player;
    const bool computer = change.driver == Change::Computer;
    if ((human && car.player) || (computer && !car.player && !car.withdrawn) || (change.driver == Change::Gone && car.withdrawn)) return;
    auto* player = dynamic_cast<funcs::PlayerFunc*>(car.find("rtf_player", false));
    auto* ai = dynamic_cast<funcs::Ai*>(car.find("rtf_ai", false));
    if (!player || !ai) throw FormatError("missing car driver");

    // A weapon that was held down must also see the release.
    funcs::Planner& before = car.player ? static_cast<funcs::Planner&>(*player) : *ai;
    for (size_t i = 0; i < funcs::Planner::kTriggers; ++i) before.pull(i, false);
    seat.away = !human;
    seat.input = seat.inputBefore = {};
    if (auto* drives = funcs::carOf(car)) drives->car.wish = {};
    const bool absent = car.withdrawn;
    car.player = human;
    car.withdrawn = change.driver == Change::Gone;
    if (match::Standing* standing = standingOf(car)) {
        if (human) standing->player = change.player;
        else standing->player.reset();
        standing->gone = car.withdrawn;
    }
    player->Func::turn(human ? Switch::On : Switch::Off);
    ai->Func::turn(computer ? Switch::On : Switch::Off);
    ai->current = {};
    // The race controller gives its own state the gate for both human
    // and computer drivers. Leave that state and its target intact.
    for (const auto& func : car.funcs) {
        if (dynamic_cast<funcs::State*>(func.get()) && !dynamic_cast<RaceDriver*>(func.get()))
            func->turn(computer ? Switch::On : Switch::Off);
        if (car.withdrawn)
            if (auto* carrier = dynamic_cast<FlagCarrier*>(func.get()))
                while (carrier->flagsCarried()) carrier->loseFlag(nullptr, false);
    }
    if (car.withdrawn) {
        clock.leaves(car);
        car.deactivate();
        return;
    }
    if (computer) {
        ai->boss = isBoss(car);
        ai->linksChanged();
    } else {
        player->boss = false;
        player->linksChanged();
    }
    if (absent && !clock.isOut(car)) car.comeBack();
}

match::Standing* World::standingOf(const Pack& car) {
    for (size_t i = 0; i < matchCars.size(); i++)
        if (matchCars[i] == &car) return &result.standings[i];
    return nullptr;
}

void World::did(match::Deed deed, const Pack& by, const Pack* victim) {
    for (size_t p = 0; p < players.size(); p++) {
        if (players[p].car != &by || players[p].away) continue;
        const auto at = std::find_if(matchCars.begin(), matchCars.end(), [&](const Ref<Pack>& car) { return car.get() == victim; });
        deed.player = p, deed.victim = victim && at != matchCars.end() ? static_cast<int>(at - matchCars.begin()) : -1;
        deeds.push_back(deed);
    }
}

// HD 0x217b88, 0x215dfc and PAL 0x15f690 enumerate the occupied
// slots once per car. Xbox 0x189900 walks the current active list.
std::vector<Ref<Pack>> startingCars(const World& world) {
    if (world.setup.rules.overdrive()) return world.matchCars;
    std::vector<Ref<Pack>> cars;
    for (const auto& pack : world.active)
        if (pack->kind() == kCar) cars.push_back(pack);
    return cars;
}

// 0x1899a0
std::vector<Pack*> World::carsNearby() const {
    std::vector<Pack*> out;
    if (!level) return out;
    for (const Ref<Pack>& pack : level->packs)
        if (pack->kind() == kCar) out.push_back(pack.get());
    for (const Player& player : players)
        if (!player.car->withdrawn && player.car->kind() == kCar && std::find(out.begin(), out.end(), player.car.get()) == out.end()) out.push_back(player.car.get());
    return out;
}

static uint8_t numberOf(const World& world, const Pack& car) {
    for (size_t i = 0; i < world.matchCars.size(); ++i)
        if (world.matchCars[i].get() == &car) return static_cast<uint8_t>(i);
    return StartPlace::kNobody;
}

void World::leaveStart(const Pack& car) {
    const uint8_t number = numberOf(*this, car);
    for (StartPlace& place : startPlaces)
        if (place.by == number) place.by = StartPlace::kNobody;
}

// HD 0x217f90, PAL 0x15f030. One draw for each marker, even one
// used just now. Only occupied car slots contribute to the crowd.
// Ours: a car that returns has dice of its own, made of the match's seed, its
// number and how often it has returned. The world's are at another number on
// a machine that is ahead of the host's word, above all with another edition.
static StartPlace& laterStart(World& world, Pack* returning) {
    Random own;
    if (returning) {
        uint32_t mixed = world.setup.seed ^ (static_cast<uint32_t>(numberOf(world, *returning)) << 8 | returning->returns++);
        for (const uint32_t by : {0x85ebca6bu, 0xc2b2ae35u}) mixed = (mixed ^ mixed >> 15) * by;  // neighbours must not begin alike
        own.set(mixed ^ mixed >> 16);
    }
    Random& random = returning ? own : world.random;
    float best = std::numeric_limits<float>::max();
    StartPlace* chosen = &world.startPlaces.front();
    for (auto& place : world.startPlaces) {
        float cost = static_cast<float>(random.next()) * (1.0f / 32767.0f) * 2.0f;
        const float busy = place.used + 8.0f - world.time();
        if (busy > 0) cost += busy * 0.25f;
        for (const auto& car : world.matchCars) {
            if (car->withdrawn || car->kind() != kCar) continue;
            const auto& at = car->body->place.position;
            const auto& speed = car->body->root().speed.linear;
            const auto& pos = place.place.position;
            const float x = pos.x.value() - (at.x.value() + speed.x.value());
            const float y = pos.y.value() - (at.y.value() + speed.y.value());
            const float z = pos.z.value() - at.z.value();
            const physics::f32 xy = static_cast<double>(x) * x + y * y;
            const physics::f32 square = static_cast<double>(z) * z + xy;
            cost += 1.0f / (square.value() + 0.125f);
        }
        if (cost < best) best = cost, chosen = &place;
    }
    chosen->used = world.time();
    return *chosen;
}

// The place that is farthest from all cars and hazards, by the sum of 1 / distance squared; one that was used in the last 8 seconds
// counts as crowded. Without places everything starts at the middle of the arena.
StartPlace& World::chooseStart(Pack* returning) {
    if (startPlaces.empty()) startPlaces.push_back({});
    const uint8_t number = returning ? numberOf(*this, *returning) : StartPlace::kNobody;
    if (number != StartPlace::kNobody)  // online the host can have brought it back already: then this is the same return
        for (StartPlace& place : startPlaces)
            if (place.by == number) return place;
    if (setup.rules.overdrive()) {
        StartPlace& place = laterStart(*this, returning);
        place.by = number;
        return place;
    }
    const std::vector<Pack*> cars = carsNearby();
    float best = 3.4028235e38f;
    size_t chosen = 0;
    for (size_t i = 0; i < startPlaces.size(); i++) {
        const StartPlace& place = startPlaces[i];
        const float busy = static_cast<float>(static_cast<double>(place.used) + 8.0 - time_);
        double crowd = busy > 0 ? static_cast<double>(busy) * 0.25 : 0.0;
        const auto add = [&](const physics::Pack& pack) {
            const physics::V3& at = pack.place.position;
            const physics::V3& speed = pack.root().speed.linear;
            const physics::f32 x = at.x + speed.x;
            const physics::f32 dx = place.place.position.x - x;
            const double dy = place.place.position.y - (at.y + speed.y);
            const double dz = place.place.position.z - at.z;
            crowd = 1.0 / ((dy * dy + dz * dz) + dx * dx + 0.125) + crowd;
        };
        for (const physics::Pack* pack : space->moving())
            if (pack->kind == kCar || pack->owner->shared->hazard) add(*pack);
        for (const Pack* car : cars) add(*car->body);
        if (crowd < best) {
            best = static_cast<float>(crowd);
            chosen = i;
        }
    }
    startPlaces[chosen].used = time_, startPlaces[chosen].by = number;
    return startPlaces[chosen];
}

}  // namespace rerun::world
