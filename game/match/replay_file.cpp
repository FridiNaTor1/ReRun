#include "match/replay_file.h"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <utility>

#include "io/file.h"
#include "io/inflate.h"

namespace rerun::match {
namespace {

// 1.0.1 and earlier have "1RRR" and everything in one piece
constexpr uint32_t kMagic = 0x52525232;  // "2RRR"
constexpr uint32_t kOldMagic = 0x52525231;
constexpr uint8_t kFormat = 1;  // another one only when the parts themselves are different; what comes new is a kind of part that earlier programs leave out

// A part: its kind, its size unpacked and packed, and the steps that the match has with it
enum Kind : uint8_t { About = 1, Steps = 2, End = 3 };
constexpr size_t kHeader = 13;

using Out = std::vector<uint8_t>;

void number(Out& out, uint64_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}
void text(Out& out, const std::string& value) {
    number(out, std::min<size_t>(value.size(), 255), 1);
    out.insert(out.end(), value.begin(), value.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(value.size(), 255)));
}
uint64_t readLong(ByteReader& in) {
    const uint64_t low = in.u32();
    return low | static_cast<uint64_t>(in.u32()) << 32;
}
std::string readText(ByteReader& in) {
    const Bytes bytes = in.bytes(in.u8());
    return {bytes.begin(), bytes.end()};
}

void part(Out& out, Kind kind, const Out& plain, uint32_t steps) {
    const Out packed = deflate(plain);
    number(out, kind, 1), number(out, plain.size(), 4), number(out, packed.size(), 4), number(out, steps, 4);
    out.insert(out.end(), packed.begin(), packed.end());
}

struct Header {
    uint8_t kind;
    uint32_t plain, packed, steps;
    explicit Header(ByteReader& in) : kind(in.u8()), plain(in.u32()), packed(in.u32()), steps(in.u32()) {}
};

constexpr std::array kAxes{&PlayerInput::thrust, &PlayerInput::turn, &PlayerInput::pitch, &PlayerInput::reverse, &PlayerInput::cameraX, &PlayerInput::cameraY};

// A hand rests or moves a little: one player's axis after another, each step as the difference to the one before, packs to a tenth
void putInputs(Out& out, const Recording& match, size_t players) {
    const size_t steps = match.steps;
    const size_t at = out.size();
    out.resize(at + steps * players * (kAxes.size() + 1) * 2);
    uint8_t* low = out.data() + at;
    const auto column = [&](auto value) {
        for (size_t p = 0; p < players; p++) {
            uint16_t before = 0;
            for (size_t i = 0; i < steps; i++) {
                const auto now = static_cast<uint16_t>(value(match.inputs[i * players + p]));
                const auto change = static_cast<uint16_t>(now - before);
                low[i] = static_cast<uint8_t>(change), low[steps + i] = static_cast<uint8_t>(change >> 8);
                before = now;
            }
            low += 2 * steps;
        }
    };
    for (const auto axis : kAxes) column([axis](const PlayerInput& i) { return i.*axis; });
    column([](const PlayerInput& i) { return i.buttons; });
}

void readInputs(ByteReader& in, Recording& match, size_t first, size_t steps, size_t players) {
    if (uint64_t{steps} * players * (kAxes.size() + 1) * 2 > in.left()) throw FormatError("a recording that ends too early");
    match.inputs.resize((first + steps) * players);
    const auto column = [&](auto set) {
        for (size_t p = 0; p < players; p++) {
            const Bytes low = in.bytes(2 * steps);
            uint16_t now = 0;
            for (size_t i = 0; i < steps; i++) {
                now = static_cast<uint16_t>(now + (low[i] | low[steps + i] << 8));
                set(match.inputs[(first + i) * players + p], now);
            }
        }
    };
    for (const auto axis : kAxes) column([axis](PlayerInput& i, uint16_t value) { i.*axis = static_cast<int16_t>(value); });
    column([](PlayerInput& i, uint16_t value) { i.buttons = value; });
}

ReplayAbout readAbout(ByteReader in) {
    ReplayAbout about;
    about.simulation = in.u32();
    about.program = readText(in), about.edition = readText(in);
    about.original = in.u8() != 0;
    about.content = readLong(in);
    about.online = in.u8() != 0;
    const Bytes seats = in.bytes(in.u8());
    about.seats.assign(seats.begin(), seats.end());
    about.setup = readRecording(in.bytes(in.left())).setup;
    for (const uint8_t seat : seats)
        if (seat >= about.setup.players.size()) throw FormatError("a recording with a seat too many");
    return about;
}

ReplayEnd readEnd(ByteReader in) {
    ReplayEnd end;
    end.over = in.u8() != 0;
    const uint8_t has = in.u8();
    const uint8_t winner = in.u8();
    const uint16_t character = in.u16();
    if (has & 1) end.winner = winner;
    if (has & 2) end.character = character;
    end.team = in.u8();
    const Bytes places = in.bytes(in.u8());
    end.places.assign(places.begin(), places.end());
    end.cars = in.u8();
    return end;
}

void readSteps(ByteReader in, Replay& out) {
    Recording& match = out.match;
    const size_t players = out.about.setup.players.size();
    if (in.u32() != match.steps) throw FormatError("a recording with a gap");
    const uint32_t steps = in.u32();
    constexpr uint32_t kMost = 1u << 24;  // six days
    if (steps > kMost || match.steps > kMost) throw FormatError("a recording that is too long");
    const uint32_t end = match.steps + steps;
    readInputs(in, match, match.steps, steps, players);
    for (uint32_t i = in.count(8); i; i--) {
        const Recording::Halt halt{in.u32(), in.u32()};
        if (halt.at > end || (!match.halts.empty() && halt.at < match.halts.back().at)) throw FormatError("a recording with a halt at no step");
        match.halts.push_back(halt);
    }
    for (uint32_t i = in.count(6); i; i--) {
        const DriverChange change{in.u32(), in.u8(), static_cast<DriverChange::Driver>(in.u8())};
        if (change.at >= end || change.player >= players || change.driver > DriverChange::Player || (!match.changes.empty() && change.at < match.changes.back().at))
            throw FormatError("invalid driver change");
        for (size_t j = match.changes.size(); j && match.changes[j - 1].at == change.at; j--)
            if (match.changes[j - 1].player == change.player) throw FormatError("two driver changes for a seat on one step");
        match.changes.push_back(change);
    }
    for (uint32_t i = in.count(8); i; i--) match.hashes.push_back(readLong(in));
    if (match.hashes.size() > end / Recording::kStepsPerHash) throw FormatError("a recording with too many hashes");
    for (uint32_t i = in.count(7); i; i--) {
        Correction correction{in.u32(), in.u8() != 0, {}};
        const Bytes state = in.bytes(in.u16());
        correction.state.assign(state.begin(), state.end());
        if (!correction.steps || correction.steps > end || (!out.corrections.empty() && correction.steps < out.corrections.back().steps))
            throw FormatError("a correction at no step");
        out.corrections.push_back(std::move(correction));
    }
    if (in.left()) throw FormatError("extra bytes in a recording");
    match.steps = end;
}

Replay old(Recording match) {
    Replay out;
    out.old = true;
    out.about.simulation = 0;
    out.about.setup = match.setup;
    out.match = std::move(match);
    return out;
}

}  // namespace

std::vector<uint8_t> replayStart(const ReplayAbout& about) {
    Out plain;
    number(plain, about.simulation, 4);
    text(plain, about.program), text(plain, about.edition);
    number(plain, about.original, 1);
    number(plain, about.content, 8);
    number(plain, about.online, 1);
    const size_t seats = std::min<size_t>(about.seats.size(), 255);
    number(plain, seats, 1);
    plain.insert(plain.end(), about.seats.begin(), about.seats.begin() + static_cast<std::ptrdiff_t>(seats));
    Recording nothing;
    nothing.setup = about.setup;
    const Out setup = writeRecording(nothing);
    plain.insert(plain.end(), setup.begin(), setup.end());
    Out out;
    number(out, kMagic, 4), number(out, kFormat, 1);
    part(out, About, plain, 0);
    return out;
}

std::vector<uint8_t> replayPart(const ReplayPart& from, size_t players) {
    const Recording& match = from.match;
    Out plain;
    number(plain, from.first, 4), number(plain, match.steps, 4);
    putInputs(plain, match, players);
    number(plain, match.halts.size(), 4);
    for (const Recording::Halt& halt : match.halts) number(plain, halt.at, 4), number(plain, halt.steps, 4);
    number(plain, match.changes.size(), 4);
    for (const DriverChange change : match.changes) number(plain, change.at, 4), number(plain, change.player, 1), number(plain, change.driver, 1);
    number(plain, match.hashes.size(), 4);
    for (const uint64_t hash : match.hashes) number(plain, hash, 8);
    number(plain, from.corrections.size(), 4);
    for (const Correction& correction : from.corrections) {
        number(plain, correction.steps, 4), number(plain, correction.late, 1), number(plain, correction.state.size(), 2);
        plain.insert(plain.end(), correction.state.begin(), correction.state.end());
    }
    Out out;
    part(out, Steps, plain, from.first + match.steps);
    return out;
}

std::vector<uint8_t> replayEnd(const ReplayEnd& end) {
    Out plain;
    number(plain, end.over, 1);
    number(plain, (end.winner ? 1 : 0) | (end.character ? 2 : 0), 1);
    number(plain, end.winner.value_or(0), 1), number(plain, end.character.value_or(0), 2), number(plain, end.team, 1);
    number(plain, end.places.size(), 1);
    plain.insert(plain.end(), end.places.begin(), end.places.end());
    number(plain, end.cars, 1);
    Out out;
    part(out, End, plain, 0);
    return out;
}

Replay readReplay(Bytes file) {
    if (file.size() >= 4 && le32(file.data()) == kOldMagic) return old(readRecording(file));
    ByteReader in(file);
    if (in.u32() != kMagic) throw FormatError("not a recording");
    if (in.u8() != kFormat) throw FormatError("a recording of another version");
    Replay out;
    bool known = false;
    while (in.left() >= kHeader) {
        const Header header(in);
        if (header.packed > in.left()) break;  // the program broke off while it wrote this
        const Bytes packed = in.bytes(header.packed);
        if (header.kind < About || header.kind > End) continue;
        if (known != (header.kind != About)) throw FormatError("a recording without a beginning");
        Out plain;
        try {
            plain = inflate(packed, header.plain);
        } catch (const FormatError&) {
            if (known) break;
            throw;
        }
        if (header.kind == About) out.about = readAbout(ByteReader(plain)), out.match.setup = out.about.setup, known = true;
        else if (header.kind == Steps) readSteps(ByteReader(plain), out);
        else out.end = readEnd(ByteReader(plain));
    }
    if (!known) throw FormatError("a recording that ends too early");
    return out;
}

ReplayHead readReplayHead(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw FormatError("cannot open " + path.string());
    const auto bytes = [&](size_t size) {
        Out out(size);
        file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
        out.resize(static_cast<size_t>(file.gcount()));
        return out;
    };
    const Out start = bytes(5);
    ReplayHead head;
    if (start.size() == 5 && le32(start.data()) == kOldMagic) {
        file.close();
        Replay whole = old(readRecording(readFile(path)));
        head.about = std::move(whole.about), head.old = true, head.steps = whole.match.steps;
        return head;
    }
    if (start.size() < 5 || le32(start.data()) != kMagic) throw FormatError("not a recording");
    if (start[4] != kFormat) throw FormatError("a recording of another version");
    file.seekg(0, std::ios::end);
    const auto size = static_cast<uint64_t>(file.tellg());
    uint64_t at = 5;
    bool known = false;
    while (at + kHeader <= size) {
        file.seekg(static_cast<std::streamoff>(at));
        const Out line = bytes(kHeader);
        if (line.size() < kHeader) break;
        ByteReader in(line);
        const Header header(in);
        at += kHeader + header.packed;
        if (at > size) break;
        constexpr uint32_t kSmall = 1u << 20;
        if (header.kind == About || header.kind == End) {
            if (header.packed > kSmall || header.plain > kSmall) throw FormatError("a recording of no known form");
            const Out packed = bytes(header.packed);
            const Out plain = inflate(packed, header.plain);
            if (header.kind == About) head.about = readAbout(ByteReader(plain)), known = true;
            else head.end = readEnd(ByteReader(plain));
        } else if (header.kind == Steps) head.steps = header.steps;
    }
    if (!known) throw FormatError("a recording that ends too early");
    return head;
}

std::vector<uint8_t> withoutNames(Bytes file) {
    if (file.size() >= 4 && le32(file.data()) == kOldMagic) {
        Recording match = readRecording(file);
        for (Player& player : match.setup.players) player.name.clear();
        return writeRecording(match);
    }
    ByteReader in(file);
    if (in.u32() != kMagic || in.u8() != kFormat) throw FormatError("not a recording");
    const Header header(in);
    if (header.kind != About) throw FormatError("a recording without a beginning");
    const Out plain = inflate(in.bytes(header.packed), header.plain);
    ReplayAbout about = readAbout(ByteReader(plain));
    for (Player& player : about.setup.players) player.name.clear();
    Out out = replayStart(about);
    const Bytes rest = file.subspan(in.at());
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

}  // namespace rerun::match
