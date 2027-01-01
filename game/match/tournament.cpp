#include "match/tournament.h"

#include <algorithm>
#include <bit>
#include <tuple>

namespace rerun::match {
namespace {

// More points, then more levels won, then the better last level. Before all of it whoever has won the level that decides
auto worth(const Tournament::Tally& t) {
    return std::tuple(t.won >> kTournamentLevels & 1, t.total(), std::popcount(t.won), t.last());
}

template <typename Of>
std::vector<Tournament::Placed> ranked(std::vector<size_t> who, const Of& of) {
    std::ranges::stable_sort(who, [&](size_t a, size_t b) { return worth(of(a)) > worth(of(b)); });
    std::vector<Tournament::Placed> out;
    for (size_t i = 0; i < who.size(); i++) out.push_back({who[i], i && worth(of(who[i])) == worth(of(who[i - 1])) ? out.back().place : i});
    return out;
}

}  // namespace

int pointsOf(const MatchSetup& setup, const MatchResult& result, size_t standing) {
    if (setup.mode == pita::GameMode::Race) return result.standings.at(standing).gates;
    const int score = result.standings.at(standing).score;
    if (setup.allFlagsAtOnce()) return result.winner == standing ? 4 : score;
    return score;
}

int Tournament::Tally::total() const {
    int sum = 0;
    for (const int score : scores) sum += score;
    return sum;
}

std::vector<size_t> Tournament::entrantsOf(const MatchSetup& setup, const MatchResult& result) const {
    std::vector<size_t> out(result.standings.size(), entrants.size());
    std::vector<size_t> computers;
    for (size_t i = 0; i < entrants.size(); i++)
        if (entrants[i].name.empty() && !entrants[i].out) computers.push_back(i);
    for (size_t i = 0; i < out.size(); i++) {
        const Standing& s = result.standings[i];
        if (!played_) out[i] = i;
        else if (s.began && *s.began < setup.players.size())
            out[i] = static_cast<size_t>(std::ranges::find(entrants, setup.players[*s.began].name, &Entrant::name) - entrants.begin());
        else if (s.computer && *s.computer < computers.size()) out[i] = computers[*s.computer];
    }
    return out;
}

void Tournament::count(const MatchSetup& setup, const MatchResult& result) {
    if (played_ >= kMostLevels) return;
    const std::vector<size_t> whose = entrantsOf(setup, result);
    if (!played_) {
        entrants.assign(result.standings.size(), {});
        teams.assign(setup.teams() ? setup.teamCount : 0, {});
        for (size_t i = 0; i < entrants.size(); i++) {
            const Standing& s = result.standings[i];
            if (s.began && *s.began < setup.players.size()) entrants[i].name = setup.players[*s.began].name;
            entrants[i].character = s.character, entrants[i].team = s.team;
        }
    }
    const auto bit = static_cast<uint8_t>(1u << played_);
    const uint8_t winners = setup.teams() ? result.winningTeam() : 0;
    for (size_t i = 0; i < whose.size(); i++) {
        if (whose[i] >= entrants.size()) continue;
        Entrant& e = entrants[whose[i]];
        const Standing& s = result.standings[i];
        e.scores.push_back(pointsOf(setup, result, i));
        if (result.winner && (setup.teams() ? s.team == winners : *result.winner == i)) e.won |= bit;
        if (s.gone) e.out = true;
        else if (!s.player) e.name.clear();
    }
    for (size_t t = 0; t < teams.size(); t++) {
        int sum = 0;
        for (size_t i = 0; i < whose.size(); i++)
            if (result.standings[i].team == t + 1) sum += pointsOf(setup, result, i);
        teams[t].scores.push_back(sum);
        if (winners == t + 1) teams[t].won |= bit;
    }
    played_++;
    // Whoever was out already has nothing of this level
    for (Entrant& e : entrants) e.scores.resize(played_);
}

void Tournament::present(const std::set<std::string>& names, bool computers) {
    const size_t least = carsAtLeast(teams.empty() ? Variant::Usual : Variant::Teams);
    size_t players = 0;
    for (const Entrant& e : entrants) players += !e.name.empty() && !e.out;
    for (Entrant& e : entrants) {
        if (e.name.empty() || e.out || names.contains(e.name)) continue;
        if (computers && --players < least) e.name.clear();
        else e.out = true;
    }
}

void Tournament::prepare(MatchSetup& setup) const {
    if (!played_) return;
    setup.computers.clear();
    if (!teams.empty()) setup.teamCount = static_cast<uint8_t>(teams.size());
    for (const Entrant& e : entrants)
        if (e.name.empty() && !e.out) setup.computers.push_back({e.character, e.team});
    for (Player& p : setup.players) {
        const auto e = std::ranges::find(entrants, p.name, &Entrant::name);
        if (e == entrants.end() || e->out) continue;
        p.team = e->team;
    }
}

bool Tournament::there(uint8_t team) const {
    return std::ranges::any_of(entrants, [team](const Entrant& e) { return !e.out && e.team == team; });
}

std::vector<Tournament::Placed> Tournament::ranking() const {
    std::vector<size_t> who;
    for (size_t i = 0; i < (teams.empty() ? entrants.size() : teams.size()); i++)
        if (teams.empty() ? !entrants[i].out : there(static_cast<uint8_t>(i + 1))) who.push_back(i);
    const auto of = [this](size_t i) -> const Tally& { return teams.empty() ? static_cast<const Tally&>(entrants[i]) : teams[i]; };
    auto out = ranked(std::move(who), of);
    // About the first place nothing decides but the points, or else one more level
    if (played_ == kTournamentLevels)
        for (Placed& p : out)
            if (of(p.index).total() == of(out.front().index).total()) p.place = 0;
    return out;
}

std::vector<Tournament::Placed> Tournament::members(uint8_t team) const {
    std::vector<size_t> who;
    for (size_t i = 0; i < entrants.size(); i++)
        if (!entrants[i].out && entrants[i].team == team) who.push_back(i);
    return ranked(std::move(who), [this](size_t i) -> const Tally& { return entrants[i]; });
}

bool Tournament::shared() const {
    if (played_ != kTournamentLevels) return false;
    const auto places = ranking();
    return places.size() > 1 && !places[1].place;
}

}  // namespace rerun::match
