#pragma once
// The character select without its picture: any number of players, each with a name, what it has unlocked and how far it is.
// Which characters somebody may take is a rule from outside, so the menu on one screen and an online lobby can use the same thing.
#include <array>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "match/characters.h"

namespace rerun::shell {

struct LineupPlayer {
    enum class State : uint8_t { Away, Choosing, Ready };
    std::string name;
    State state = State::Away;
    std::optional<match::CharacterId> character;  // while choosing as well: it is taken as soon as it is shown
    std::set<match::CharacterId> locked;          // for this player
};

class Lineup {
public:
    enum class Mark : uint8_t { Free, Locked, Taken };
    using Rule = std::function<Mark(const Lineup&, size_t player, match::CharacterId)>;

    // As on the console: open for this player and with nobody else (0x1bf70)
    static Mark oneOfEach(const Lineup& lineup, size_t player, match::CharacterId id);
    // Open for this player, as often as wanted
    static Mark anyNumber(const Lineup& lineup, size_t player, match::CharacterId id);

    Lineup(size_t howMany, size_t characters, Rule rule = oneOfEach) : players(howMany), characters_(characters), rule_(std::move(rule)) {}
    void setRule(Rule rule) { rule_ = std::move(rule); }

    std::vector<LineupPlayer> players;

    Mark mark(size_t player, match::CharacterId id) const { return rule_(*this, player, id); }
    // Takes the character if it is free, else the next one that is; `way` +1: the one before, -1: the one after. False: there is none
    bool take(size_t player, std::optional<match::CharacterId> wanted, int way = -1);
    bool turn(size_t player, int way);  // on to the next free one
    void leave(size_t player) { players[player].character.reset(), players[player].state = LineupPlayer::State::Away; }

    size_t count(LineupPlayer::State state) const;
    bool allReady() const { return count(LineupPlayer::State::Ready) > 0 && !count(LineupPlayer::State::Choosing); }

private:
    size_t characters_;
    Rule rule_;
};

}  // namespace rerun::shell
