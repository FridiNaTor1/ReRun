#include "match/recording.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>

namespace rerun::match {
namespace {

constexpr uint32_t kMagic = 0x52525231;  // "1RRR"
constexpr uint32_t kFixedDrivers = 6;    // unchanged on disk for matches without driver changes
constexpr uint32_t kChanges = 7;         // and for those that are no part of a tournament
constexpr uint32_t kTournament = 8;      // to 9: had a mark for each car, by which only some could win. Only those without a mark are played
constexpr uint32_t kTimed = 9;
constexpr uint32_t kSevenCars = 10;      // and for all without teams. Up to it an event with teams was filled up to seven cars, from the next on to eight
constexpr uint32_t kXboxOnly = 4;        // without what stands at the end of the later ones: played by the Xbox's rules, step for step the same
constexpr uint32_t kNoGoals = 5;         // without Overdrive's goals, which it did not have yet: only those by the Xbox's rules are played

class Writer {
public:
    template <typename T>
    void number(T value) {
        using U = std::make_unsigned_t<T>;
        const auto bits = static_cast<U>(value);
        for (size_t i = 0; i < sizeof(T); i++) out.push_back(static_cast<uint8_t>(static_cast<uint64_t>(bits) >> (8 * i)));
    }
    void text(const std::string& value) {
        number(static_cast<uint32_t>(value.size()));
        out.insert(out.end(), value.begin(), value.end());
    }
    void numbers(const NumberSet& set) {
        number(static_cast<uint32_t>(set.words().size()));
        for (const uint32_t word : set.words()) number(word);
    }
    std::vector<uint8_t> out;
};

std::string readText(ByteReader& in) {
    const Bytes bytes = in.bytes(in.u32());
    return {bytes.begin(), bytes.end()};
}
NumberSet readNumbers(ByteReader& in) {
    std::vector<uint32_t> words(in.count(4));
    for (uint32_t& word : words) word = in.u32();
    return NumberSet(std::move(words));
}
uint64_t readLong(ByteReader& in) {
    const uint64_t low = in.u32();
    return low | static_cast<uint64_t>(in.u32()) << 32;
}

}  // namespace

std::span<const DriverChange> Recording::drivers(uint32_t number) const {
    if (changes.empty()) return {};
    const auto here = std::ranges::equal_range(changes, number, {}, &DriverChange::at);
    return {here.begin(), here.end()};
}

std::vector<uint8_t> writeRecording(const Recording& r) {
    Writer w;
    w.number(kMagic);
    const MatchSetup& s = r.setup;
    const uint32_t version = s.teams() && !s.unevenTeams ? Recording::kVersion : s.rules.minutes || !s.computers.empty() ? kSevenCars : r.changes.empty() ? kFixedDrivers : kChanges;
    w.number(version);
    w.text(s.level);
    // An event that the three do not have is a number that no earlier recording has: what it needs stands right behind it and with each player
    w.number(eventNumber(s.mode, s.variant));
    if (s.variant != Variant::Usual) w.number(static_cast<int32_t>(s.rules.teamSmacksToWin)), w.number(s.teamCount);
    w.number(static_cast<int32_t>(s.rules.smacksToWin));
    w.number(static_cast<int32_t>(s.rules.gatesToWin));
    w.number(static_cast<int32_t>(s.rules.flagsAtStart));
    w.number(std::bit_cast<uint32_t>(s.rules.secondsPerFlag));
    w.number(static_cast<uint8_t>(s.rules.computerCars));
    w.numbers(s.rules.weaponsOff);
    w.number(static_cast<uint8_t>(s.demo));
    w.number(static_cast<uint8_t>(s.opening));
    w.numbers(s.lockedWeapons);
    w.number(s.viewsOnScreen);
    w.number(s.seed);
    w.number(static_cast<uint32_t>(s.players.size()));
    for (const Player& player : s.players) {
        w.text(player.name);
        w.number(player.character);
        w.number(static_cast<uint8_t>(player.difficulty));
        if (s.teams()) w.number(player.team), w.number(static_cast<uint8_t>(player.racer));
    }
    w.number(r.steps);
    for (const PlayerInput& i : r.inputs) {
        for (const int16_t axis : {i.thrust, i.turn, i.pitch, i.reverse, i.cameraX, i.cameraY}) w.number(axis);
        w.number(static_cast<uint8_t>(i.buttons));
    }
    w.number(static_cast<uint32_t>(r.halts.size()));
    for (const Recording::Halt& halt : r.halts) w.number(halt.at), w.number(halt.steps);
    w.number(static_cast<uint32_t>(r.hashes.size()));
    for (const uint64_t hash : r.hashes) w.number(hash);
    w.number(static_cast<uint8_t>(s.rules.set));
    for (const PlayerInput& i : r.inputs) w.number(static_cast<uint8_t>(i.buttons >> 8));
    w.number(static_cast<int32_t>(s.rules.lapsToWin));
    w.number(static_cast<int32_t>(s.rules.flagPointsToWin));
    if (version >= kSevenCars) {
        w.number(static_cast<uint32_t>(s.computers.size()));
        for (const Computer& computer : s.computers) w.number(computer.character), w.number(computer.team);
        w.number(static_cast<uint8_t>(s.rules.minutes));
    }
    if (version >= kChanges) {
        w.number(static_cast<uint32_t>(r.changes.size()));
        for (const DriverChange change : r.changes) {
            w.number(change.at);
            w.number(change.player);
            w.number(static_cast<uint8_t>(change.driver));
        }
    }
    return std::move(w.out);
}

Recording readRecording(Bytes file) {
    ByteReader in(file);
    if (in.u32() != kMagic) throw FormatError("not a recording");
    const uint32_t version = in.u32();
    if (version < kXboxOnly || version > Recording::kVersion) throw FormatError("a recording of another version");
    Recording r;
    MatchSetup& s = r.setup;
    s.level = readText(in);
    const uint8_t event = in.u8();
    if (event >= kAllEvents.size()) throw FormatError("a recording of an unknown event");
    s.mode = kAllEvents[event].mode, s.variant = kAllEvents[event].variant;
    s.unevenTeams = s.teams() && version <= kSevenCars;
    if (s.variant != Variant::Usual) s.rules.teamSmacksToWin = static_cast<int32_t>(in.u32()), s.teamCount = in.u8();
    s.rules.smacksToWin = static_cast<int32_t>(in.u32());
    s.rules.gatesToWin = static_cast<int32_t>(in.u32());
    s.rules.flagsAtStart = static_cast<int32_t>(in.u32());
    s.rules.secondsPerFlag = in.f32();
    s.rules.computerCars = in.u8() != 0;
    s.rules.weaponsOff = readNumbers(in);
    s.demo = in.u8() != 0;
    s.opening = in.u8() != 0;
    s.lockedWeapons = readNumbers(in);
    s.viewsOnScreen = in.u8();
    s.seed = in.u32();
    const uint32_t players = in.u32();
    if (players > kMaxPlayers) throw FormatError("a recording with too many players");
    for (uint32_t i = 0; i < players; i++) {
        Player player;
        player.name = readText(in);
        player.character = in.u16();
        player.difficulty = static_cast<Difficulty>(in.u8());
        if (s.teams()) player.team = in.u8(), player.racer = in.u8() != 0;
        s.players.push_back(std::move(player));
    }
    // Whether there are such characters shows when it is played
    if (const char* wrong = problem(s, std::numeric_limits<size_t>::max())) throw FormatError(std::string("a recording of a match with ") + wrong);
    r.steps = in.u32();
    constexpr size_t kInputBytes = 13;
    const uint64_t count = uint64_t{r.steps} * players;
    if (count * kInputBytes > in.left()) throw FormatError("a recording that ends too early");
    r.inputs.resize(count);
    for (PlayerInput& i : r.inputs) {
        for (int16_t* axis : {&i.thrust, &i.turn, &i.pitch, &i.reverse, &i.cameraX, &i.cameraY}) *axis = static_cast<int16_t>(in.u16());
        i.buttons = in.u8();
    }
    r.halts.resize(in.count(8));
    for (Recording::Halt& halt : r.halts) halt.at = in.u32(), halt.steps = in.u32();
    const uint32_t hashes = in.u32();
    const uint64_t after = version == kXboxOnly ? 0 : 1 + count + (version == kNoGoals ? 0 : 8);
    if (uint64_t{hashes} * 8 + after > in.left()) throw FormatError("a recording that ends too early");
    for (uint32_t i = 0; i < hashes; i++) r.hashes.push_back(readLong(in));
    s.rules.set = after && in.u8() != 0 ? RuleSet::Overdrive : RuleSet::Xbox;
    if (after)
        for (PlayerInput& i : r.inputs) i.buttons = static_cast<uint16_t>(i.buttons | in.u8() << 8);
    if (version == kNoGoals && s.rules.overdrive()) throw FormatError("a recording of another version");
    if (version >= kFixedDrivers) s.rules.lapsToWin = static_cast<int32_t>(in.u32()), s.rules.flagPointsToWin = static_cast<int32_t>(in.u32());
    if (version >= kTournament) {
        const bool marks = version <= kTimed;
        bool marked = false;
        s.computers.resize(in.count(marks ? 4 : 3));
        for (Computer& computer : s.computers) {
            computer.character = in.u16(), computer.team = in.u8();
            if (marks) marked |= in.u8() != 0;
        }
        for (uint32_t i = 0; marks && i < players; i++) marked |= in.u8() != 0;
        if (marked) throw FormatError("a recording of another version");
    }
    if (version >= kTimed) s.rules.minutes = in.u8();
    if (const char* wrong = problem(s, std::numeric_limits<size_t>::max())) throw FormatError(std::string("a recording of a match with ") + wrong);
    if (version >= kChanges) {
        const auto countChanges = in.count(6);
        std::array<bool, kMaxPlayers> seen{};
        for (size_t i = 0; i < countChanges; ++i) {
            const DriverChange change{in.u32(), in.u8(), static_cast<DriverChange::Driver>(in.u8())};
            if (change.at >= r.steps || change.player >= players || change.driver > DriverChange::Player ||
                (i && change.at < r.changes.back().at))
                throw FormatError("invalid driver change");
            if (!i || change.at != r.changes.back().at) seen.fill(false);
            if (seen[change.player]) throw FormatError("two driver changes for a seat on one step");
            seen[change.player] = true;
            r.changes.push_back(change);
        }
    }
    if (in.left()) throw FormatError("extra bytes after a recording");
    return r;
}

}  // namespace rerun::match
