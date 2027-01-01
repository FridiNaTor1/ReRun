#pragma once
// What goes into a match and what comes out. The original restarts its program between the menus and a match and leaves
// this in the launch data (0x27b70 writes, 0x27980 reads); here it is passed on.
//
// MatchSetup is the same on every machine that plays the match, down to the last field: the simulation reads nothing else
// but this and the inputs of each step. Pads, views, looks and volumes of one machine are in Seat and never go to the simulation.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "match/characters.h"
#include "match/number_set.h"
#include "pita/pack.h"

namespace rerun::match {

// The only limit there is. The original: 4 players (0x2bf700) and 7 cars (0x1859c0), which follow from its lists, not from a number here.
constexpr size_t kMaxPlayers = 64;
constexpr size_t kCarsAtLeast = 7;  // the original's, with the computer's if they take part. What an event is filled up to: carsAtLeast

enum class Difficulty : uint8_t { ToonTraining, ToonPro, InsaneToon };

// Xbox: the original's, which every comparison with it needs. Overdrive: what the versions after it have, for everybody whichever is installed:
// stunts, boost, health to pick up, double smacks in a slide, faster falling, gates counted in laps, more points for more flags at once
enum class RuleSet : uint8_t { Xbox, Overdrive };
constexpr RuleSet kUsualRuleSet = RuleSet::Overdrive;

// The modes that the later versions have in their programs and in no menu. Each stands on one of the three and has its arena, its
// places at the start and its course: Teams on the race and on smacks, Coins (52 Pickup) on the flags.
enum class Variant : uint8_t { Usual, Teams, Coins };
constexpr bool exists(pita::GameMode mode, Variant variant) {
    switch (variant) {
        case Variant::Usual: return static_cast<size_t>(mode) < pita::kGameModes;
        case Variant::Teams: return mode == pita::GameMode::Race || mode == pita::GameMode::Smacks;
        case Variant::Coins: return mode == pita::GameMode::Flags;
    }
    return false;
}
// One number for both, in recordings and on the way to others: 0 to 2 the three modes, then Team Gate Relay, Team Smack Attack, 52 Pickup
struct Event {
    pita::GameMode mode = pita::GameMode::Smacks;
    Variant variant = Variant::Usual;
    bool operator==(const Event&) const = default;
};
constexpr std::array<Event, 6> kAllEvents{{{pita::GameMode::Flags, Variant::Usual}, {pita::GameMode::Race, Variant::Usual}, {pita::GameMode::Smacks, Variant::Usual},
                                           {pita::GameMode::Race, Variant::Teams}, {pita::GameMode::Smacks, Variant::Teams}, {pita::GameMode::Flags, Variant::Coins}}};
constexpr uint8_t eventNumber(pita::GameMode mode, Variant variant) {
    for (size_t i = 0; i < kAllEvents.size(); i++)
        if (kAllEvents[i] == Event{mode, variant}) return static_cast<uint8_t>(i);
    return 0xff;  // there is no such
}

// As the tools and the lists of rooms call them
constexpr std::array<std::string_view, kAllEvents.size()> kEventNames{"flags", "race", "smacks", "team-race", "team-smacks", "pickup"};
constexpr std::optional<Event> eventNamed(std::string_view name) {
    for (size_t i = 0; i < kEventNames.size(); i++)
        if (kEventNames[i] == name) return kAllEvents[i];
    return std::nullopt;
}

// So many cars there are with the computer's, whoever plays. Ours: one more in the events with teams, or they would never be of the same size
constexpr size_t carsAtLeast(Variant variant) { return variant == Variant::Teams ? kCarsAtLeast + 1 : kCarsAtLeast; }

// Teams have numbers from 1; 0: none, where nobody has a team. The original has two, 1 orange and 2 blue. Ours: more for many cars, of four at most
constexpr uint8_t kMostTeams = 16, kTeamAtMost = 4;
constexpr uint8_t teamsFor(size_t cars) { return cars <= 8 ? 2 : static_cast<uint8_t>(std::min<size_t>((cars + 3) / 4, kMostTeams)); }

struct Rules {
    RuleSet set = kUsualRuleSet;    // the host's choice, the same for all in a match
    int smacksToWin = kUsualRuleSet == RuleSet::Overdrive ? 300 : 500;  // `num_frags`: 300 to 1000 in the menu; Overdrive 100 to 1000
    int gatesToWin = 20;            // `num_laps`: 10 to 50. The original counts in a byte: 255 is the most
    int flagsAtStart = 4;           // `num_flags`
    float secondsPerFlag = 100;     // `flagIncrementFrequency`: one more flag each time; below 0 never
    // Overdrive counts these in place of gates and of all flags at once, and always keeps `flagsAtStart` flags in the arena
    int lapsToWin = 8;              // 2 to 20 in its menu; it counts in a byte too, and one more than these is won: 254 is the most
    int flagPointsToWin = 10;       // 10 to 55: n flags brought in at once are n (n + 1) / 2 points
    int teamSmacksToWin = 1000;     // `num_frags_team`, what a team has together: 300 to 1500 in its menu page (PS2 0x11acf0)
    static constexpr int kCentsToWin = 52;  // PS2 0x201a00
    // Ours, online: a match has a time of so many minutes (world/match_time.h); 0: none. With more than kManyCars in Flag Rally by the original's rules, and with
    // more than kManyForCoins in 52 Pickup, nobody may ever get everything together
    int minutes = 0;
    static constexpr int kMostMinutes = 60, kMinutes = 20, kCoinMinutes = 5, kManyCars = 32, kManyForCoins = 16;
    bool computerCars = true;       // `nukeAis` off. A human takes the place of the computer's car of the same character, else of any
    NumberSet weaponsOff;           // numbers of weapons that do not appear: the bits missing in `weaponEnableFlags`

    bool overdrive() const { return set == RuleSet::Overdrive; }
    // What is counted up to: smacks, gates or laps, points for flags; 4 under the Xbox's rules, all flags at once
    int goal(pita::GameMode mode, Variant variant = Variant::Usual) const {
        if (variant == Variant::Coins) return kCentsToWin;
        if (variant == Variant::Teams && mode == pita::GameMode::Smacks) return teamSmacksToWin;
        switch (mode) {
            case pita::GameMode::Smacks: return smacksToWin;
            case pita::GameMode::Race: return overdrive() ? lapsToWin : gatesToWin;
            case pita::GameMode::Flags: return overdrive() ? flagPointsToWin : 4;
        }
        return 0;
    }
    static Rules usual(RuleSet set) {
        Rules rules;
        rules.set = set;
        rules.smacksToWin = set == RuleSet::Overdrive ? 300 : 500;
        return rules;
    }
    bool operator==(const Rules&) const = default;
};

struct Player {
    std::string name;            // UTF-8; for the pages only
    CharacterId character = 0;   // in the disc's list (LevelData::characters). May be the same for several: whoever makes the setup decides that
    Difficulty difficulty = Difficulty::ToonPro;
    uint8_t team = 0;            // Variant::Teams: from 1 to teamCount; 0 goes where the fewest are
    bool racer = false;          // Team Gate Relay: wants to be the one whose gates count for the team

    bool operator==(const Player&) const = default;
};

// Ours: a computer's car that somebody has asked for, instead of those that the arena would bring
struct Computer {
    CharacterId character = 0;
    uint8_t team = 0;

    bool operator==(const Computer&) const = default;
};

struct MatchSetup {
    std::string level;                                // the arena's level file, without its ending
    pita::GameMode mode = pita::GameMode::Smacks;
    Variant variant = Variant::Usual;                 // the original has none of them; they have its rules too
    uint8_t teamCount = 2;                            // Variant::Teams: 2 to kMostTeams. Whose player has no team, and every computer, goes where the fewest are
    Rules rules;
    std::vector<Player> players;                      // the humans, in the order of their inputs in a step
    std::vector<Computer> computers;                  // exactly these cars for the computer: a tournament's next level (tournament.h). Empty: the original's choice
    bool demo = false;                                // 0x2bf9d4: nobody plays, computer cars only; `players` is empty. With `opening` a camera goes from car to car
    bool opening = false;                             // `doIntroSequence`: the camera goes from driver to driver first; without it everybody drives at once
    NumberSet lockedWeapons;                          // 0x2befcc: locked for all players; the arena opens its own two itself
    // How many views share a screen, as the original's rules see it (0x2a340c: 1, 1.75, 3). It changes who may shoot at whom, so it is
    // one number for the whole match: the players at one screen; online always 1, also when two of the players share a screen.
    uint8_t viewsOnScreen = 1;
    uint32_t seed = 1;                                // state of the random generator when the level starts
    bool unevenTeams = false;                         // only recordings from before carsAtLeast: their events with teams had seven cars like all others

    bool teams() const { return variant == Variant::Teams; }
    size_t carsAtLeast() const { return unevenTeams ? kCarsAtLeast : match::carsAtLeast(variant); }
    bool coins() const { return variant == Variant::Coins; }
    bool flags() const { return mode == pita::GameMode::Flags && !coins(); }  // that are carried to the winner's circle
    bool allFlagsAtOnce() const { return flags() && !rules.overdrive(); }  // the original's Flag Rally: no points
    void set(Event event) { mode = event.mode, variant = event.variant; }
    int goal() const { return rules.goal(mode, variant); }
    bool operator==(const MatchSetup&) const = default;
};

// From where somebody sees their car (the later versions' `view_distance`): theirs, but the middle one is the Xbox version's only one, one degree beside it
enum class CarView : uint8_t { Near, Usual, Far };
constexpr int kCarViews = 3;

// Who sits at this machine: one for each view, in the order of the views
struct Seat {
    size_t player = 0;  // index in MatchSetup::players
    int pad = 0;        // number of the input device
};

// 0x1853c0: the average of the humans' settings, halves up
constexpr Difficulty difficultyOf(const std::vector<Player>& players, Difficulty without = Difficulty::ToonPro) {
    if (players.empty()) return without;
    size_t sum = players.size() / 2;
    for (const Player& player : players) sum += static_cast<size_t>(player.difficulty);
    return static_cast<Difficulty>(sum / players.size());
}

// Null if a match can be made of it, else what is wrong: for setups that come from outside. `characters`: how many there are
const char* problem(const MatchSetup& setup, size_t characters);

// ---- What comes out

struct Standing {
    std::optional<size_t> player;  // index in MatchSetup::players; none: the computer
    CharacterId character = 0;
    int score = 0;                 // smacks, gates or flags on the car, by the mode. Overdrive: the lap it is in, points for flags
    int gates = 0;                 // Overdrive's race: all it has gone through, for the display and its sound
    int deaths = 0;
    int place = 0;                 // 0: first
    uint8_t team = 0;              // Variant::Teams: from 1 to teamCount
    bool racer = false;            // Team Gate Relay: the one of its team that races
    std::optional<size_t> began;   // the player who had the car at the start, whoever drives it now
    std::optional<size_t> computer;  // index in MatchSetup::computers
    bool gone = false;             // the player has left and nobody drives the car
};

// Kept by the simulation all the time and only read by the shell
struct MatchResult {
    std::vector<Standing> standings;     // one for each car, in the order of the cars
    std::optional<size_t> winner;        // index in `standings`, from the step in which it is won (rh_winController 0x744a0)
    uint32_t wonAtStep = 0;
    bool over = false;                   // a quarter of a second later: nothing moves any more (0x73e60 sets the time scale to 0)
    // rh_renderModePickup 0x78b30: looks that each player has found, bit 0 Plastic, 1 Pencil, 2 television, 3 chalkboard. As long as `players`.
    std::vector<uint8_t> looksFound;

    // What a team has: the smacks of all its cars, or what its racer has
    int teamScore(uint8_t team) const {
        int sum = 0;
        for (const Standing& s : standings)
            if (s.team == team) sum += s.score;
        return sum;
    }
    uint8_t winningTeam() const { return winner ? standings[*winner].team : 0; }
};

}  // namespace rerun::match
