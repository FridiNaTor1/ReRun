#pragma once
// A tournament in a room: the three arenas of an area one after the other, and one more level when the first place is shared after them.
// The host counts nothing for the others: everybody adds up the results that all agree on (match/tournament.h), so any of them can go on as the host.
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "match/tournament.h"

namespace rerun {
class ByteReader;
}
namespace rerun::online::lobby {

struct Settings;
struct State;

constexpr uint8_t kAreas = 4, kRounds = match::kTournamentLevels, kDecider = kRounds;  // the areas from 1: desert, jungle, Transylvania, space

// An area's arena by its place in the game's own list (every edition has the same), a name that every edition's files are found by
std::string seriesArena(uint8_t area, uint8_t round);
bool mayRepeat(const Settings& settings);  // an event that a tournament can have
// Boss Bash decides, or the area's last arena once more under the original rules and when somebody in the room has the Xbox's version alone
struct Level {
    std::string arena, content;
    bool operator==(const Level&) const = default;
};
Level levelOf(const State& room, uint8_t round);

std::vector<uint8_t> pack(const match::Tournament& table);
match::Tournament unpackTournament(ByteReader& in);  // throws FormatError

}  // namespace rerun::online::lobby
