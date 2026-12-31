#include "shell/lineup.h"

#include <algorithm>

namespace rerun::shell {

Lineup::Mark Lineup::anyNumber(const Lineup& lineup, size_t player, match::CharacterId id) {
    return lineup.players[player].locked.contains(id) ? Mark::Locked : Mark::Free;
}

Lineup::Mark Lineup::oneOfEach(const Lineup& lineup, size_t player, match::CharacterId id) {
    if (anyNumber(lineup, player, id) == Mark::Locked) return Mark::Locked;
    for (size_t other = 0; other < lineup.players.size(); other++)
        if (other != player && lineup.players[other].character == id) return Mark::Taken;
    return Mark::Free;
}

bool Lineup::take(size_t player, std::optional<match::CharacterId> wanted, int way) {
    LineupPlayer& p = players[player];
    const int count = static_cast<int>(characters_);
    if (!count) return false;
    int at = wanted ? *wanted : way > 0 ? count - 1 : 0;
    for (int tries = 0; tries < count; tries++, at = (at - way + count) % count) {
        if (mark(player, static_cast<match::CharacterId>(at)) != Mark::Free) continue;
        p.character = static_cast<match::CharacterId>(at);
        return true;
    }
    return false;
}

bool Lineup::turn(size_t player, int way) {
    const int count = static_cast<int>(characters_);
    const auto now = players[player].character;
    if (!now || !count) return take(player, {}, way);
    return take(player, static_cast<match::CharacterId>((*now - way + count) % count), way);
}

size_t Lineup::count(LineupPlayer::State state) const {
    return static_cast<size_t>(std::count_if(players.begin(), players.end(), [&](const LineupPlayer& p) { return p.state == state; }));
}

}  // namespace rerun::shell
