#include "online/lobby/series.h"

#include <algorithm>
#include <array>

#include "io/byte_reader.h"
#include "online/lobby/lobby.h"
#include "online/session/wire.h"

namespace rerun::online::lobby {
namespace {

using session::wire::put;

void tally(std::vector<uint8_t>& out, const match::Tournament::Tally& t) {
    put(out, t.won, 1);
    for (const int score : t.scores) put(out, static_cast<uint32_t>(score), 4);
}

void tally(ByteReader& in, size_t levels, match::Tournament::Tally& t, int cars) {
    t.won = in.u8();
    if (t.won >> levels) throw FormatError("Tournament level");
    for (size_t i = 0; i < levels; i++) {
        const int score = static_cast<int32_t>(in.u32()), most = cars * session::wire::kMostPoints;
        if (score < -most || score > most) throw FormatError("Tournament score");
        t.scores.push_back(score);
    }
}

}  // namespace

std::string seriesArena(uint8_t area, uint8_t round) {
    constexpr std::array<std::array<const char*, kRounds>, kAreas> kNames{{{"ds2", "ds1", "ds4"}, {"jg1", "jg2", "jg3"}, {"tr2", "tr3", "tr1"}, {"sp3", "sp2", "sp1"}}};
    return std::string("rh_") + kNames.at(area - 1u).at(round) + "_arena";
}

bool mayRepeat(const Settings& s) { return s.variant != match::Variant::Coins; }

Level levelOf(const State& room, uint8_t round) {
    const Settings& s = room.settings;
    if (round < kDecider) return {seriesArena(s.series, round), s.content};
    const auto later = [](const Member& m) { return covers(m.content, "ps2"); };
    if (!s.rules.overdrive() || !std::ranges::all_of(room.members, later)) return {seriesArena(s.series, kRounds - 1), s.content};
    return {"rh_sp4_arena", s.content == "xbox" ? room.members.front().content : s.content};
}

std::vector<uint8_t> pack(const match::Tournament& table) {
    std::vector<uint8_t> out;
    put(out, table.levels(), 1);
    if (!table.levels()) return out;
    put(out, table.entrants.size(), 1), put(out, table.teams.size(), 1);
    for (const auto& e : table.entrants) {
        put(out, e.name.size(), 1);
        out.insert(out.end(), e.name.begin(), e.name.end());
        put(out, e.character, 2), put(out, e.team, 1), put(out, e.out, 1);
        tally(out, e);
    }
    for (const auto& t : table.teams) tally(out, t);
    return out;
}

match::Tournament unpackTournament(ByteReader& in) {
    match::Tournament table;
    const size_t levels = in.u8();
    if (levels > match::kMostLevels) throw FormatError("Tournament levels");
    if (!levels) return table;
    table.played(levels);
    table.entrants.resize(in.u8()), table.teams.resize(in.u8());
    if (table.entrants.empty() || table.entrants.size() > match::kMaxPlayers || table.teams.size() > match::kMostTeams) throw FormatError("Tournament size");
    for (auto& e : table.entrants) {
        const auto name = in.bytes(in.u8());
        e.name.assign(name.begin(), name.end());
        if (e.name.size() > 64 || std::ranges::any_of(name, [](uint8_t c) { return c < 32 || c == 127; })) throw FormatError("Tournament name");
        e.character = in.u16(), e.team = in.u8();
        const auto out = in.u8();
        if (out > 1 || e.team > table.teams.size()) throw FormatError("Tournament player");
        e.out = out;
        tally(in, levels, e, 1);
    }
    for (auto& t : table.teams) tally(in, levels, t, match::kMaxPlayers);
    return table;
}

}  // namespace rerun::online::lobby
