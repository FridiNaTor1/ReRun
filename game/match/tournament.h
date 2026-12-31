#pragma once
// Ours: several matches with the same cars, whose scores are added up. A player is found again by the name, a computer by its place in
// MatchSetup::computers. Nothing here knows where the matches come from, online or at one machine.
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "match/match.h"

namespace rerun::match {

constexpr size_t kTournamentLevels = kArenasInWorld;  // an area's
constexpr size_t kMostLevels = kTournamentLevels + 1;  // when the first place is shared: whoever wins this one wins the tournament, also from the last place

// What a car brings home from a level. In a race all gates that it has gone through, for laps would leave everybody on the last one with as many as the
// winner. Else what the winner's page shows (0x75000): under the Xbox's rules the one who brings four flags home has 4
int pointsOf(const MatchSetup& setup, const MatchResult& result, size_t standing);

struct Tournament {
    // What a car or a team has brought home, level by level
    struct Tally {
        std::vector<int> scores;
        uint8_t won = 0;    // a bit for each level
        int total() const;
        int last() const { return scores.empty() ? 0 : scores.back(); }
        bool operator==(const Tally&) const = default;
    };
    struct Entrant : Tally {
        std::string name;  // empty: the computer drives
        CharacterId character = 0;
        uint8_t team = 0;
        bool out = false;  // has left, and nobody took the car over
        bool operator==(const Entrant&) const = default;
    };
    struct Placed {
        size_t index;  // of the entrant, or the number of the team less one
        size_t place;  // 0: first; the same for those whom nothing tells apart
        bool operator==(const Placed&) const = default;
    };

    std::vector<Entrant> entrants;
    std::vector<Tally> teams;  // empty: everybody for himself

    size_t levels() const { return played_; }  // counted so far
    void played(size_t levels) { played_ = levels; }

    // Adds a level that is over. With the first one everybody comes in
    void count(const MatchSetup& setup, const MatchResult& result);
    // For each car of a match, in the order of its standings, its entrant. Before count(): of the setup that prepare() has made
    std::vector<size_t> entrantsOf(const MatchSetup& setup, const MatchResult& result) const;
    // Between two levels: a car whose player is not there any more goes to the computer while fewer than `least` players are left, else it is out
    void present(const std::set<std::string>& names, bool computers, size_t least = kCarsAtLeast);
    // The same computers and teams for the next level. The players are in it already
    void prepare(MatchSetup& setup) const;

    std::vector<Placed> ranking() const;             // of entrants that are not out, or of teams, the best first
    std::vector<Placed> members(uint8_t team) const;  // of a team that are not out, the best first
    bool shared() const;   // the first place, after the three levels: one more has to decide
    bool finished() const { return played_ >= kMostLevels || (played_ == kTournamentLevels && !shared()); }

    bool operator==(const Tournament&) const = default;

private:
    size_t played_ = 0;
    bool there(uint8_t team) const;
};

}  // namespace rerun::match
