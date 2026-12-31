// Teams: who is in which, and whose gates count. The program takes both from its team page (slot +19 and +1a, PS2 0x37a350), which nobody has
// finished; so how the rest is spread is ours
#include <algorithm>
#include <array>

#include "data/disc.h"
#include "funcs/match_parts.h"
#include "match/characters.h"
#include "world/match_grid.h"
#include "world/world.h"

namespace rerun::world {

void World::makeTeams() {
    std::array<int, match::kMostTeams + 1> size{};
    std::vector<match::Standing>& all = result.standings;
    const auto join = [&](match::Standing& s, uint8_t team) { s.team = team, size[team]++; };
    for (match::Standing& s : all)
        if (const uint8_t team = s.player ? setup.players[*s.player].team : s.computer ? setup.computers[*s.computer].team : 0) join(s, team);
    // The others where the fewest are: players first, they stand before the computers
    const auto teams = size.begin() + 1;
    for (match::Standing& s : all)
        if (!s.team) join(s, static_cast<uint8_t>(std::min_element(teams, teams + setup.teamCount) - size.begin()));
    for (size_t i = 0; i < all.size(); i++) matchCars[i]->team = all[i].team;
    if (setup.mode != pita::GameMode::Race) return;
    for (uint8_t team = 1; team <= setup.teamCount; team++) {
        match::Standing* racer = nullptr;
        for (match::Standing& s : all) {  // who wants to, else the first player, else the first computer
            if (s.team != team) continue;
            const bool wants = s.player && setup.players[*s.player].racer;
            if (!racer || (wants && !(racer->player && setup.players[*racer->player].racer))) racer = &s;
        }
        if (racer) racer->racer = true;
    }
}

std::vector<std::vector<size_t>> teamGroups(const World& world) {
    std::vector<std::vector<size_t>> out;
    const auto& all = world.result.standings;
    for (uint8_t team = 1; team <= world.setup.teamCount; team++) {
        std::vector<size_t> members;
        for (size_t i = 0; i < all.size(); i++)
            if (all[i].team == team) members.push_back(i);
        std::ranges::stable_partition(members, [&](size_t i) { return all[i].racer; });  // in the middle
        for (size_t at = 0; at < members.size(); at += match::kTeamAtMost)
            out.emplace_back(members.begin() + static_cast<std::ptrdiff_t>(at), members.begin() + static_cast<std::ptrdiff_t>(std::min(at + match::kTeamAtMost, members.size())));
    }
    return out;
}

// Ours: who is in a team starts side by side with it. Which team stands where is up to the match's dice, so in a relay nobody is behind on purpose
void World::placeTeams() {
    const auto groups = teamGroups(*this);
    auto places = teamStarts(*this, groups.size());
    for (size_t i = places.size(); i > 1; i--) std::swap(places[i - 1], places[random.below(static_cast<uint32_t>(i))]);
    std::vector<physics::V3> taken;
    const auto put = [&](size_t index, const physics::Pose& at) {
        Pack& car = *matchCars[index];
        const auto ground = setup.rules.overdrive() ? groundBelow(at, &car) : std::nullopt;
        car.setPlace(ground ? *ground : at);
        taken.push_back(at.position);
    };
    for (size_t g = 0; g < std::min(groups.size(), places.size()); g++)
        for (size_t i = 0; i < groups[g].size(); i++) put(groups[g][i], places[g][i]);
    // With teams of five and more there can be more groups than places for them: these stay by themselves, but not inside of others
    const auto free = [&](const physics::V3& at) { return std::ranges::none_of(taken, [&](const physics::V3& other) { return physics::squared(at - other) < 25; }); };
    for (size_t g = places.size(); g < groups.size() && !places.empty(); g++)
        for (const size_t i : groups[g]) {
            if (const auto& at = matchCars[i]->body->place.position; free(at)) {
                taken.push_back(at);
                continue;
            }
            const auto other = std::ranges::find_if(startPlaces, [&](const StartPlace& place) { return free(place.place.position); });
            if (other != startPlaces.end()) put(i, other->place);
        }
    // By the original's rules the cameras are there already
    for (size_t i = 0; i < cameras.size(); i++) cameras[i] = Camera::behind(*this, *players[i].car);
}

// PS2 0x1a6430: every car of the later versions has a place for it, and the shared level the two flags. Those of a third
// team and on are given their colour when they are drawn. Where only the Xbox's things are nobody has one
void World::raiseTeamFlags() {
    constexpr std::array<const char*, 2> kFlags{"rh_TeamFlagA", "rh_TeamFlagB"};
    // In the order of the characters. An Xbox car stands in for its later one, whose place is on the same root
    constexpr std::array<std::string_view, match::kCharacters.size()> kLaterCars{"jhViolet", "jhBTBruno", "jhSinder", "jhDominique", "jhFowlmouth",
                                                                                "jhFlemming", "jhWhackAngus", "jhTWrecks", "jhCountEarl", "jhBrain"};
    if (data_.arenaContent() != ArenaContent::Later || !data_.hasBatch(kFlags[0]) || !data_.hasBatch(kFlags[1])) return;
    for (size_t i = 0; i < matchCars.size(); i++) {
        const match::Standing& standing = result.standings[i];
        const pita::Pack* car = standing.character < kLaterCars.size() ? data_.laterPictures().pack(kLaterCars[standing.character]) : &matchCars[i]->shared->data;
        if (!car) continue;
        for (const pita::Object& object : car->objects) {
            if (!object.info || object.info->name != "l1_rtf_mount" || object.byte(0x36) != 4) continue;
            const physics::Pose place{{object.number(0x0c), object.number(0x10), object.number(0x14)}, {}};
            if (const Ref<Pack> flag = makeBatch(kFlags[(standing.team - 1u) % 2])) flag->attachLater(matchCars[i]->root(), place);
            break;
        }
    }
}

// What stands where flags are brought to has nothing to do in 52 Pickup
void removeCircle(Level& level) {
    std::erase_if(level.packs, [](const Ref<Pack>& pack) {
        const auto* goal = dynamic_cast<const FlagGoal*>(pack->find("rh_flagSensor", false));
        return goal && goal->endsTheLevel();
    });
}

}  // namespace rerun::world
