#include "match/match.h"

#include <cmath>

namespace rerun::match {

const char* problem(const MatchSetup& setup, size_t characters) {
    if (setup.level.empty()) return "no arena";
    if (static_cast<size_t>(setup.mode) >= pita::kGameModes) return "no such mode";
    if (!exists(setup.mode, setup.variant)) return "no such event";
    if (setup.variant != Variant::Usual && !setup.rules.overdrive()) return "an event of the later versions, which has Overdrive's rules only";
    if (setup.teams() && (setup.teamCount < 2 || setup.teamCount > kMostTeams)) return "teams: 2 to 16";
    if (setup.demo != setup.players.empty()) return "a match needs players, a demo has none";
    if (setup.players.size() > kMaxPlayers) return "too many players";
    for (const Player& player : setup.players) {
        if (player.character >= characters) return "no such character";
        if (player.difficulty > Difficulty::InsaneToon) return "no such difficulty";
        if (player.team > (setup.teams() ? setup.teamCount : 0)) return "no such team";
    }
    if (setup.players.size() + setup.computers.size() > kMaxPlayers) return "too many cars";
    if (!setup.computers.empty() && (setup.demo || !setup.rules.computerCars)) return "computers in a match without";
    for (const Computer& computer : setup.computers) {
        if (computer.character >= characters) return "no such character";
        if (computer.team > (setup.teams() ? setup.teamCount : 0)) return "no such team";
    }
    const Rules& rules = setup.rules;
    if (rules.minutes < 0 || rules.minutes > Rules::kMostMinutes) return "a time of 1 to 60 minutes";
    if (rules.smacksToWin < 1) return "no smacks to win";
    if (rules.teamSmacksToWin < 1) return "no smacks to win";
    if (rules.gatesToWin < 1 || rules.gatesToWin > 255) return "gates to win: 1 to 255";
    if (rules.lapsToWin < 1 || rules.lapsToWin > 254) return "laps to win: 1 to 254";
    if (rules.flagPointsToWin < 1) return "no points to win";
    if (rules.flagsAtStart < 0) return "less than no flags";
    if (!std::isfinite(rules.secondsPerFlag) || rules.secondsPerFlag == 0) return "no time between flags";
    if (setup.viewsOnScreen < 1) return "no view";
    return nullptr;
}

}  // namespace rerun::match
