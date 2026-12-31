#include "online/lobby/lobby.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <random>
#include <set>
#include <utility>

#include "io/byte_reader.h"
#include "io/text.h"
#include "online/lobby/lots.h"

namespace rerun::online::lobby {
namespace {

constexpr uint8_t kSnapshot = 0xa0, kChoose = 0xa1, kSay = 0xa2;
constexpr uint8_t kJoin = 0xa3, kRefused = 0xa4, kWatch = 0xa5;
constexpr uint8_t kSeats = 0xa8, kCursors = 0xa9;  // 0xa6 and 0xa7 belong to the service
constexpr size_t kHistory = 32, kBans = 128, kWeaponWords = 1024;
constexpr size_t kEarly = 64, kEarlyBytes = 1024;  // of one member, but for a whole room

bool text(std::string_view s, size_t max) {
    return !s.empty() && s.size() <= max &&
           std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

bool valid(const Settings& s) {
    auto& r = s.rules;
    return text(s.version, 32) && text(s.content, 255) && text(s.hash, 255) && text(s.arena, 255) &&
           !((s.content == "xbox" || !r.overdrive()) && sameText(s.arena, "rh_sp4_arena")) &&
           s.series <= kAreas && s.capacity && s.capacity <= match::kMaxPlayers && s.characters && match::exists(s.mode, s.variant) &&
           (s.variant == match::Variant::Usual || r.overdrive()) && !(s.variant == match::Variant::Coins && s.content == "xbox") && (!s.series || mayRepeat(s)) &&
           s.difficulty <= match::Difficulty::InsaneToon && r.set <= match::RuleSet::Overdrive && r.smacksToWin > 0 && r.teamSmacksToWin > 0 && r.gatesToWin > 0 && r.gatesToWin <= 255 &&
           r.lapsToWin > 0 && r.lapsToWin <= 254 && r.flagPointsToWin > 0 &&
           r.minutes >= 0 && r.minutes <= match::Rules::kMostMinutes && r.flagsAtStart >= 0 && r.secondsPerFlag != 0 && std::isfinite(r.secondsPerFlag) && r.weaponsOff.words().size() <= kWeaponWords;
}

// Players are known by their names: one at a machine has the account's, the others that and a word more. An account has no
// space, so nobody can sit down under the name of somebody else
bool valid(const Member& m) {
    std::set<std::string_view> names;
    return text(m.account, 30) && !m.seats.empty() && m.seats.size() <= match::kMaxPlayers && std::ranges::all_of(m.seats, [&](const Seat& seat) {
        return text(seat.name, 64) && (seat.name == m.account || seat.name.starts_with(m.account + " ")) && names.insert(seat.name).second;
    });
}

std::string folded(std::string name) {
    for (auto& c : name) if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
    return name;
}

void reset(State& room) {
    std::set<match::CharacterId> taken;
    const bool unique = room.oneOfEach();
    for (auto& member : room.members) for (auto& seat : member.seats) {
        seat.ready = false;
        if (unique && seat.character && !taken.insert(*seat.character).second) seat.character.reset();
    }
    room.settingsRevision = room.revision + 1;
}

struct Writer {
    std::vector<uint8_t> data;
    void u8(uint8_t x) { data.push_back(x); }
    void u32(uint32_t x) {
        for (unsigned i = 0; i < 4; ++i) u8(uint8_t(x >> (8 * i)));
    }
    void u64(uint64_t x) { u32(uint32_t(x)); u32(uint32_t(x >> 32)); }
    void string(std::string_view s) {
        u32(uint32_t(s.size()));
        data.insert(data.end(), s.begin(), s.end());
    }
};

struct Reader : ByteReader {
    using ByteReader::ByteReader;
    uint64_t u64() {
        const uint64_t lo = u32();
        return lo | uint64_t(u32()) << 32;
    }
    uint32_t limited(size_t max) {
        auto value = u32();
        if (value > max) throw FormatError("Lobby value out of range");
        return value;
    }
    std::string string(size_t max) {
        auto value = bytes(limited(max));
        std::string result(value.begin(), value.end());
        if (!text(result, max)) throw FormatError("Invalid lobby text");
        return result;
    }
};

// Who sits at a machine: names, each with the number of its picture
bool people(Writer& w, const std::vector<std::string>& names, std::span<const uint8_t> pictures) {
    for (size_t i = 0; i < names.size(); ++i) {
        if (!text(names[i], 64)) return false;
        w.string(names[i]);
        w.u8(i < pictures.size() ? pictures[i] : avatars::kUsual);
    }
    return true;
}

Seat person(Reader& in) {
    Seat seat{in.string(64)};
    seat.avatar = avatars::valid(in.u8());
    return seat;
}

std::vector<uint8_t> encode(const State& state) {
    Writer w;
    w.u8(kSnapshot);
    w.u64(state.revision);
    w.u64(state.settingsRevision);
    w.u8(state.running);
    w.u64(state.matchRevision);
    w.u32(state.seed);
    w.u8(state.opening);
    w.u8(state.round);
    w.u8(state.borrowed);
    const auto table = pack(state.table);
    w.data.insert(w.data.end(), table.begin(), table.end());
    w.u32(state.countdown);
    auto& s = state.settings;
    w.string(s.version);
    w.string(s.content);
    w.string(s.hash);
    w.string(s.arena);
    w.u8(match::eventNumber(s.mode, s.variant));
    w.u32(s.characters);
    w.u8(s.capacity);
    w.u8(s.unique);
    w.u8(s.password);
    w.u8(s.sameEditionOnly);
    w.u8(s.series);
    w.u8(uint8_t(s.difficulty));
    auto& rules = s.rules;
    w.u8(uint8_t(rules.set));
    w.u32(rules.smacksToWin);
    w.u32(rules.gatesToWin);
    w.u32(rules.flagsAtStart);
    w.u32(std::bit_cast<uint32_t>(rules.secondsPerFlag));
    w.u32(rules.lapsToWin);
    w.u32(rules.flagPointsToWin);
    w.u32(rules.teamSmacksToWin);
    w.u8(uint8_t(rules.minutes));
    w.u8(rules.computerCars);
    w.u32(rules.weaponsOff.words().size());
    for (auto word : rules.weaponsOff.words()) w.u32(word);
    w.u32(state.members.size());
    for (auto& member : state.members) {
        w.u32(member.peer);
        w.string(member.account);
        w.u8(member.phone);
        w.u8(member.waiting);
        // A room can have 64 members as well as a full chat and ban
        // list. Only a different installed set needs its own string.
        w.u8(member.watching);
        w.u8(member.content != s.content);
        if (member.content != s.content) w.string(member.content);
        w.u8(member.edition != member.content);
        if (member.edition != member.content) w.string(member.edition);
        w.u8(member.hash != s.hash);
        if (member.hash != s.hash) w.string(member.hash);
        w.u8(member.group);
        w.u32(member.seats.size());
        for (auto& seat : member.seats) {
            w.string(seat.name);
            w.u32(seat.character ? *seat.character + 1 : 0);
            w.u8(seat.look);
            w.u8(seat.ready);
            w.u8(seat.avatar);
            w.u8(seat.team);
        }
    }
    w.u32(state.banned.size());
    for (auto& name : state.banned) w.string(name);
    w.u32(state.chat.size());
    for (auto& line : state.chat) {
        w.string(line.account);
        w.string(line.text);
    }
    return std::move(w.data);
}

State decode(Reader& in) {
    State state;
    state.revision = in.u64();
    state.settingsRevision = in.u64();
    state.running = in.u8();
    state.matchRevision = in.u64();
    state.seed = in.u32();
    state.opening = in.u8();
    state.round = in.u8();
    state.borrowed = in.u8();
    state.table = unpackTournament(in);
    state.countdown = uint16_t(in.limited(kCountdown));
    if (state.round > kDecider || state.round != state.table.levels() || (state.round && !state.running) || (state.running && state.countdown)) throw FormatError("Lobby round");
    if (state.matchRevision > state.revision || state.running != bool(state.matchRevision)) throw FormatError("Lobby match");
    auto& s = state.settings;
    s.version = in.string(32);
    s.content = in.string(255);
    s.hash = in.string(255);
    s.arena = in.string(255);
    const auto event = in.u8();
    if (event >= match::kAllEvents.size()) throw FormatError("Lobby event");
    s.mode = match::kAllEvents[event].mode, s.variant = match::kAllEvents[event].variant;
    s.characters = uint16_t(in.limited(65535));
    s.capacity = in.u8();
    s.unique = in.u8();
    s.password = in.u8();
    s.sameEditionOnly = in.u8();
    s.series = in.u8();
    s.difficulty = match::Difficulty(in.u8());
    auto& rules = s.rules;
    rules.set = match::RuleSet(in.u8());
    rules.smacksToWin = int(in.u32());
    rules.gatesToWin = int(in.u32());
    rules.flagsAtStart = int(in.u32());
    rules.secondsPerFlag = in.f32();
    rules.lapsToWin = int(in.u32());
    rules.flagPointsToWin = int(in.u32());
    rules.teamSmacksToWin = int(in.u32());
    rules.minutes = in.u8();
    rules.computerCars = in.u8();
    std::vector<uint32_t> words(in.limited(kWeaponWords));
    for (auto& word : words) word = in.u32();
    rules.weaponsOff = match::NumberSet(std::move(words));
    if (!valid(s) || state.settingsRevision > state.revision || (state.round && !s.series)) throw FormatError("Lobby settings");
    const auto& table = state.table;
    if (state.round && (table.teams.size() < 2) == (s.variant == match::Variant::Teams)) throw FormatError("Tournament teams");
    if (std::ranges::any_of(table.entrants, [&](const auto& e) { return e.character >= s.characters; })) throw FormatError("Tournament character");
    std::set<Peer> peers;
    std::set<std::string> names;
    std::set<match::CharacterId> taken;
    bool duplicates = false;
    size_t remaining = s.capacity;
    for (auto n = in.limited(s.capacity); n; --n) {
        Member m{in.u32(), in.string(30), {}, bool(in.u8()), bool(in.u8())};
        m.watching = in.u8();
        m.content = in.u8() ? in.string(4) : s.content;
        m.edition = in.u8() ? in.string(32) : m.content;
        m.hash = in.u8() ? in.string(255) : s.hash;
        m.group = in.u8();
        if (!covers(m.content, s.content)) throw FormatError("Unsupported lobby content");
        if (m.watching && !m.waiting) throw FormatError("Lobby spectator");
        if (!peers.insert(m.peer).second || !names.insert(folded(m.account)).second ||
            (m.phone && s.capacity > kPhoneLimit) || (m.waiting && !state.running)) throw FormatError("Lobby member");
        for (auto count = in.limited(remaining); count; --count) {
            Seat seat{in.string(64)};
            auto number = in.limited(s.characters);
            if (number) {
                seat.character = uint16_t(number - 1);
                if (!taken.insert(*seat.character).second) duplicates = true;
            }
            seat.look = in.u8();
            seat.ready = in.u8();
            seat.avatar = avatars::valid(in.u8());
            seat.team = in.u8();
            if (seat.look > 2 || seat.team > kTeams || (seat.ready && !number)) throw FormatError("Lobby choice");
            m.seats.push_back(std::move(seat));
            --remaining;
        }
        if (!valid(m)) throw FormatError("Lobby seats");
        state.members.push_back(std::move(m));
    }
    if (duplicates && !state.running && state.oneOfEach()) throw FormatError("Duplicate character");
    for (auto count = in.limited(kBans); count; --count) state.banned.push_back(in.string(30));
    for (auto count = in.limited(kHistory); count; --count) state.chat.push_back({in.string(30), in.string(400)});
    if (in.left()) throw FormatError("Lobby trailing bytes");
    return state;
}

}  // namespace

bool sameArena(std::string_view a, std::string_view b) {
    return sameText(a, b) || (a.size() > 3 && b.size() > 3 && a[2] == '_' && b[2] == '_' && sameText(a.substr(3), b.substr(3)));
}

bool covers(std::string_view installed, std::string_view required) {
    const bool later = installed == "ps2" || installed == "ps3";
    return !installed.empty() && (installed == required ||
           (later && (required == "xbox" || required == "ps2" || required == "ps3")));
}

std::string_view reason(Admission refusal) {
    switch (refusal) {
    case Admission::Joined: return {};
    case Admission::NotHost: return "Only the host can admit players";
    case Admission::Invalid: return "Invalid lobby request";
    case Admission::Banned: return "This account is banned from the room";
    case Admission::Password: return "Incorrect room password";
    case Admission::Version: return "Game versions differ";
    case Admission::Content: return "Required match content is missing";
    case Admission::Phone: return "Phones support rooms of up to 16 players";
    case Admission::Full: return "The room is full";
    case Admission::Duplicate: return "Already in the room";
    case Admission::Edition: return "This test room requires the host's edition";
    case Admission::BossBash: return "Boss Bash requires PS2 or HD content. Choose a * room";
    case Admission::Weapons: return "Missing later weapons (Scimitar, Javelin, TNT Sheep, Cloak, Lightning). Choose a * room";
    }
    return "Lobby admission refused";
}

bool State::follows(Peer id) const {
    for (const auto& m : members) if (m.peer == id) {
        const auto& host = members.front();
        return m.hash != host.hash || m.edition != host.edition || m.content != host.content;
    }
    return false;
}

size_t State::players() const {
    size_t count = 0;
    for (auto& m : members) count += m.seats.size();
    return count;
}

bool State::oneOfEach() const { return settings.unique && players() <= kUniqueLimit; }

bool State::allReady() const {
    if (members.empty() || running) return false;
    for (auto& member : members) for (auto& seat : member.seats) if (!seat.ready) return false;
    return true;
}

bool State::hostReady() const { return !members.empty() && !members.front().seats.empty() && members.front().seats.front().ready; }

std::vector<match::CharacterId> State::computers(std::span<const match::CharacterId> order) const {
    std::vector<match::CharacterId> result;
    if (!settings.rules.computerCars) return result;
    std::set<match::CharacterId> taken;
    size_t humans = 0;
    for (auto& member : members) if (!member.waiting) for (auto& seat : member.seats) {
        ++humans;
        if (seat.character) taken.insert(*seat.character);
    }
    for (auto id : order) {
        if (result.size() + humans >= kComputerFill) break;
        if (id < settings.characters && taken.insert(id).second) result.push_back(id);
    }
    return result;
}

Lobby::Lobby(Link& transport, Peer host) : link(transport), leader(host) {}

Lobby::Lobby(Link& transport, Member host, Settings settings) : Lobby(transport, transport.self()) {
    if (!valid(settings) || host.peer != leader) throw std::invalid_argument("Lobby host settings");
    room.settings = settings;
    if (settings.series) room.settings.arena = seriesArena(settings.series, 0);
    // What the host has installed can be more than the match uses.
    const auto installed = host.content.empty() ? settings.content : host.content;
    if (admit(std::move(host), settings.version, installed, settings.hash, true) != Admission::Joined)
        throw std::invalid_argument("Lobby host");
}

void Lobby::changed() {
    if (!room.running) {
        const bool drawn = room.settings.variant == match::Variant::Teams && room.hostReady();
        if (!drawn) clearLots(room), lotsSeen = 0;
        else drawLots(room, std::random_device{}());
    }
    ++room.revision;
    moved.clear();
    movedFrom = room.revision;
}

void Lobby::count(uint16_t left) {
    expired = false;
    if (room.countdown == left) return;
    room.countdown = left;
    changed();
}

bool Lobby::advance(uint32_t elapsed) {
    const uint32_t left = room.countdown > elapsed ? room.countdown - elapsed : 0;
    if (!hosting()) {
        // Zero means that nobody counts. The host says when it starts.
        if (room.countdown) room.countdown = uint16_t(std::max(left, 1u));
        return false;
    }
    if (room.running) return false;
    if (!room.hostReady()) {
        count(0);
        return false;
    }
    // By lot who plays with whom: everybody is to see that first
    const uint32_t unseen = room.settings.variant == match::Variant::Teams ? kLotsShown - std::min(lotsSeen, kLotsShown) : 0;
    lotsSeen += std::min(elapsed, kLotsShown);
    if (expired || (room.allReady() && !unseen)) return true;
    if (room.allReady() && (!room.countdown || left > unseen)) {
        count(static_cast<uint16_t>(unseen));
        return false;
    }
    if (!room.countdown) {
        count(kCountdown);
        return false;
    }
    room.countdown = uint16_t(left);
    return expired = !left;
}

void Lobby::settle() {
    if (!hosting() || !expired || room.running) return;
    const bool unique = room.oneOfEach();
    std::set<match::CharacterId> taken;
    for (const auto& m : room.members) for (const auto& seat : m.seats) if (seat.character) taken.insert(*seat.character);
    for (auto& m : room.members) for (auto& seat : m.seats) {
        // The drivers that everybody has come first in the list
        if (!seat.character) for (match::CharacterId id = 0; id < room.settings.characters; ++id) {
            if (unique && taken.contains(id)) continue;
            seat.character = id;
            taken.insert(id);
            break;
        }
        seat.ready = seat.character.has_value();
    }
    changed();
}

bool Lobby::requestJoin(std::string_view version, std::string_view content, std::string_view hash,
                        const std::vector<std::string>& names, bool phone, std::string_view edition,
                        std::span<const uint8_t> avatars) {
    if (edition.empty()) edition = content;
    if (edition != content && !text(edition, 32)) return false;
    if (hosting() || !room.members.empty() || !text(version, 32) || !text(content, 255) || !text(hash, 255) ||
        names.empty() || names.size() > match::kMaxPlayers) return false;
    Writer w;
    w.u8(kJoin);
    w.string(version);
    w.string(content);
    w.string(hash);
    w.string(edition);
    w.u8(phone);
    w.u8(uint8_t(names.size()));
    if (!people(w, names, avatars)) return false;
    if (!link.send(leader, w.data, true)) return false;
    denied.reset();
    return true;
}

bool Lobby::joinRequest(const Message& message) {
    return message.reliable && !message.bytes.empty() && message.bytes.front() == kJoin && message.bytes.size() <= Link::kReliable;
}

Admission Lobby::admit(const Message& message, const std::map<Peer, std::string>& connected, std::span<const std::string> staging) {
    if (!hosting()) return Admission::NotHost;
    auto account = connected.find(message.from);
    if (!joinRequest(message) || account == connected.end() || staging.empty()) return Admission::Invalid;
    try {
        Reader in(message.bytes);
        in.u8();
        auto version = in.string(32);
        auto content = in.string(255);
        auto hash = in.string(255);
        Member who{message.from, account->second, {}};
        who.edition = in.string(255);
        auto phone = in.u8(), count = in.u8();
        if (phone > 1 || !count || count > match::kMaxPlayers) return Admission::Invalid;
        who.phone = phone;
        for (unsigned i = 0; i < count; ++i) who.seats.push_back(person(in));
        if (in.left()) return Admission::Invalid;
        auto result = admit(std::move(who), version, content, hash, true, staging);
        if (result != Admission::Joined) {
            const uint8_t reply[]{kRefused, uint8_t(result)};
            link.send(message.from, reply, true);
        }
        return result;
    } catch (const FormatError&) {
        return Admission::Invalid;
    }
}

Admission Lobby::admit(Member who, std::string_view version, std::string_view content, std::string_view hash, bool verified,
                       std::span<const std::string> staging) {
    if (!hosting()) return Admission::NotHost;
    if (!valid(who)) return Admission::Invalid;
    auto& s = room.settings;
    auto name = folded(who.account);
    if (std::find(room.banned.begin(), room.banned.end(), name) != room.banned.end()) return Admission::Banned;
    if (s.password && !verified) return Admission::Password;
    if (s.version != version) return Admission::Version;
    if (!text(content, 255) || !text(hash, 255)) return Admission::Invalid;
    if (who.edition.empty()) who.edition = content;
    if (who.edition != content && !text(who.edition, 32)) return Admission::Invalid;
    if (!room.members.empty() && s.sameEditionOnly && room.members.front().edition != who.edition) return Admission::Edition;
    if (!covers(content, s.content)) {
        if (content == "xbox" && (s.content == "ps2" || s.content == "ps3"))
            return sameText(s.arena, "rh_sp4_arena") ? Admission::BossBash : Admission::Weapons;
        return Admission::Content;
    }
    if (s.content != "xbox" && s.content != "ps2" && s.content != "ps3" && hash != s.hash) return Admission::Content;
    who.content = content;
    who.hash = hash;
    if (who.phone && s.capacity > kPhoneLimit) return Admission::Phone;
    for (auto& m : room.members) if (m.peer == who.peer || folded(m.account) == name) return Admission::Duplicate;
    const auto others = static_cast<size_t>(std::ranges::count_if(held, [&](const auto& kept) {
        return folded(kept) != name && std::ranges::none_of(room.members, [&](const Member& m) { return folded(m.account) == folded(kept); });
    }));
    if (room.players() + who.seats.size() + others > s.capacity) return Admission::Full;
    auto position = room.members.end();
    if (!staging.empty()) {
        if (room.members.empty() || room.members.front().account != staging.front()) return Admission::Invalid;
        auto joined = std::find(staging.begin(), staging.end(), who.account);
        if (joined == staging.end()) return Admission::Invalid;
        position = std::find_if(room.members.begin(), room.members.end(), [&](const Member& other) {
            return std::find(joined + 1, staging.end(), other.account) != staging.end();
        });
    }
    for (auto& seat : who.seats) seat = Seat{.name = seat.name, .avatar = avatars::valid(seat.avatar)};
    who.waiting = room.running;
    who.watching = false;
    who.group = 0;
    sent.erase(who.peer);
    room.members.insert(position, std::move(who));
    changed();
    return Admission::Joined;
}

const Member* Lobby::without(std::string_view content) const {
    if (content == room.settings.content) return nullptr;
    const auto it = std::ranges::find_if(room.members, [&](const Member& m) { return !covers(m.content, content); });
    return it == room.members.end() ? nullptr : &*it;
}

bool Lobby::configure(Settings s) {
    auto& old = room.settings;
    if (!hosting() || room.running || !valid(s) || s.capacity < room.players() || s.version != old.version ||
        without(s.content) || s.hash != old.hash || s.characters != old.characters || s.password != old.password) return false;
    for (auto& m : room.members) if (m.phone && s.capacity > kPhoneLimit) return false;
    if (s.sameEditionOnly) for (const auto& m : room.members)
        if (m.edition != room.members.front().edition) return false;
    if (s.series) s.arena = seriesArena(s.series, 0);
    old = std::move(s);
    reset(room);
    changed();
    return true;
}

// Every starter must see the original roster even if a later change
// arrives while the reliable send window is full.
void Lobby::launch(uint32_t seed) {
    room.seed = seed;
    room.matchRevision = room.revision + 1;
    changed();
    const auto snapshot = encode(room);
    for (auto& m : room.members) if (m.peer != leader) launches[m.peer] = snapshot;
}

void Lobby::endSeries() {
    room.table = {};
    room.round = 0;
    if (std::exchange(room.borrowed, false)) room.settings.content = "xbox";
    if (room.settings.series) room.settings.arena = seriesArena(room.settings.series, 0);
}

void Lobby::group(const std::map<std::string, uint8_t>& groups) {
    if (!hosting()) return;
    bool other = false;
    for (auto& m : room.members) {
        const auto it = groups.find(m.account);
        const uint8_t now = it == groups.end() ? 0 : it->second;
        other |= std::exchange(m.group, now) != now;
    }
    if (other) changed();
}

bool Lobby::running(bool on, uint32_t seed, bool opening) {
    if (!hosting() || room.running == on || (on && !room.allReady())) return false;
    room.running = on;
    room.countdown = 0;
    expired = false;
    endSeries();
    if (on) {
        room.opening = opening;
        launch(seed);
        return true;
    }
    room.matchRevision = 0;
    launches.clear();
    for (auto& m : room.members) m.waiting = m.watching = false;
    reset(room);
    changed();
    return true;
}

bool Lobby::next(match::Tournament table, uint32_t seed) {
    if (!hosting() || !room.running || !room.settings.series || table.finished() || table.levels() < room.round || table.levels() > room.round + 1u)
        return false;
    auto members = room.members;
    const auto entrant = [&](const std::string& name) {
        const auto it = std::ranges::find_if(table.entrants, [&](const auto& e) { return !e.out && !e.name.empty() && e.name == name; });
        return it == table.entrants.end() ? nullptr : &*it;
    };
    if (table.levels()) {
        for (auto& m : members) {
            const bool known = std::ranges::all_of(m.seats, [&](const Seat& seat) { return entrant(seat.name); });
            if (!known) m.waiting = true;
            if (!known || !m.waiting) continue;
            m.waiting = m.watching = false;
            for (auto& seat : m.seats) seat.character = entrant(seat.name)->character, seat.ready = true;
        }
    }
    if (members.front().waiting) return false;  // the host drives
    room.members = std::move(members);
    if (room.settings.variant == match::Variant::Teams) {
        if (!table.levels()) drawLots(room, seed);  // begun anew without the one who has left
        else for (auto& m : room.members) for (auto& seat : m.seats) seat.team = m.waiting ? 0 : entrant(seat.name) ? entrant(seat.name)->team : 0;
    }
    room.round = static_cast<uint8_t>(table.levels());
    auto level = levelOf(room, room.round);
    room.borrowed |= room.settings.content != level.content;
    room.settings.arena = std::move(level.arena), room.settings.content = std::move(level.content);
    room.table = std::move(table);
    launch(seed);
    return true;
}

bool Lobby::ban(Peer id) {
    if (!hosting() || id == leader || room.banned.size() >= kBans) return false;
    for (auto& m : room.members) if (m.peer == id) {
        room.banned.push_back(folded(m.account));
        departed(id);
        return true;
    }
    return false;
}

void Lobby::departed(Peer id) {
    if (!hosting() && id != leader) return;
    const bool unique = room.oneOfEach();
    if (!std::erase_if(room.members, [id](auto& m) { return m.peer == id; })) return;
    sent.erase(id);
    launches.erase(id);
    if (id == leader && !room.members.empty()) {
        leader = room.members.front().peer;
        // A guest may have received a later snapshot than the successor.
        // Compare revision numbers only within a single host's stream.
        awaitingHostSnapshot = !hosting();
        sent.clear();
        room.countdown = 0;  // the next host counts for itself
    }
    if (!room.running && !unique && room.oneOfEach()) reset(room);
    if (hosting()) changed();
    early.erase(id);
    auto said = std::exchange(early, {});
    for (auto& [peer, messages] : said) {
        if (hosting() || peer == leader) for (auto& bytes : messages) accept({peer, std::move(bytes), true});
        else early.insert({peer, std::move(messages)});
    }
}

void Lobby::keep(const Message& message) {
    if (std::ranges::find(room.members, message.from, &Member::peer) == room.members.end()) return;
    auto& said = early[message.from];
    const bool whole = message.bytes.front() == kSnapshot;
    if (whole) said.clear();
    if (whole || (said.size() < kEarly && message.bytes.size() <= kEarlyBytes)) said.push_back(message.bytes);
}

bool Lobby::submit(std::vector<uint8_t> bytes) {
    return hosting() ? accept({leader, std::move(bytes), true}) : link.send(leader, bytes, true);
}

bool Lobby::choose(uint8_t slot, match::CharacterId character, uint8_t look, bool ready) {
    Writer w;
    w.u8(kChoose);
    w.u64(room.settingsRevision);
    w.u8(slot);
    w.u32(character);
    w.u8(look);
    w.u8(ready);
    return submit(std::move(w.data));
}

bool Lobby::watch(bool on) {
    Writer w;
    w.u8(kWatch);
    w.u64(room.matchRevision);
    w.u8(on);
    return submit(std::move(w.data));
}

bool Lobby::seats(const std::vector<std::string>& names, std::span<const uint8_t> avatars) {
    if (names.empty() || names.size() > kLocalSeats || room.running) return false;
    Writer w;
    w.u8(kSeats);
    w.u8(uint8_t(names.size()));
    if (!people(w, names, avatars)) return false;
    return submit(std::move(w.data));
}

bool Lobby::say(std::string_view message) {
    if (!text(message, 400)) return false;
    Writer w;
    w.u8(kSay);
    w.string(message);
    return submit(std::move(w.data));
}

bool Lobby::accept(const Message& message) {
    if (!message.reliable || message.bytes.size() > Link::kReliable) return false;
    try {
        Reader in(message.bytes);
        const auto kind = in.u8();
        if (!hosting() && message.from != leader) {
            keep(message);
            return false;
        }
        if (kind == kRefused) {
            if (hosting() || !room.members.empty()) return false;
            auto reason = in.u8();
            if (in.left() || reason < uint8_t(Admission::Invalid) || reason > uint8_t(Admission::Weapons)) return false;
            denied = Admission(reason);
            return true;
        }
        if (kind == kSnapshot) {
            if (hosting()) return false;
            auto snapshot = decode(in);
            if ((!awaitingHostSnapshot && snapshot.revision <= room.revision) || snapshot.members.empty() || snapshot.members.front().peer != leader)
                return false;
            awaitingHostSnapshot = false;
            denied.reset();
            room = std::move(snapshot);
            return true;
        }
        if (kind == kCursors) {
            if (hosting() || awaitingHostSnapshot || in.u64() != room.revision) return false;
            State next = room;
            next.revision = in.u64();
            if (next.revision <= room.revision) return false;
            for (auto count = in.limited(match::kMaxPlayers); count; --count) {
                const auto peer = in.u32();
                const auto slot = in.u8();
                const auto id = in.limited(room.settings.characters - 1u);
                const auto look = in.u8();
                const auto who = std::ranges::find(next.members, peer, &Member::peer);
                if (who == next.members.end() || slot >= who->seats.size() || look > 2) return false;
                auto& seat = who->seats[slot];
                seat.character = uint16_t(id), seat.look = look, seat.ready = false;
            }
            std::set<match::CharacterId> once;
            if (next.oneOfEach()) for (const auto& m : next.members) for (const auto& seat : m.seats)
                if (seat.character && !once.insert(*seat.character).second) return false;
            if (in.left()) return false;
            room = std::move(next);
            return true;
        }
        if (!hosting()) return false;
        auto member = std::find_if(room.members.begin(), room.members.end(), [&](auto& m) { return m.peer == message.from; });
        if (member == room.members.end()) return false;
        if (kind == kChoose) {
            if (room.running || in.u64() != room.settingsRevision) return false;
            auto slot = in.u8();
            auto id = in.u32();
            auto look = in.u8(), ready = in.u8();
            if (in.left() || slot >= member->seats.size() || id >= room.settings.characters || look > 2 || ready > 1) return false;
            auto& seat = member->seats[slot];
            if (room.oneOfEach()) for (auto& m : room.members) for (auto& other : m.seats)
                if (&seat != &other && other.character == id) return false;
            const bool cursor = !seat.ready && !ready;
            seat.character = uint16_t(id);
            seat.look = look;
            seat.ready = ready;
            if (cursor) {
                ++room.revision;
                moved.insert({member->peer, slot});
                return true;
            }
        } else if (kind == kWatch) {
            if (!member->waiting || in.u64() != room.matchRevision) return false;
            const auto on = in.u8();
            if (on > 1 || in.left()) return false;
            member->watching = on;
        } else if (kind == kSeats) {
            const auto count = in.u8();
            if (room.running || !count || count > kLocalSeats || room.players() - member->seats.size() + count > room.settings.capacity) return false;
            std::vector<Seat> wanted;
            for (unsigned i = 0; i < count; ++i) {
                Seat seat = person(in);
                const auto old = std::ranges::find(member->seats, seat.name, &Seat::name);
                if (old != member->seats.end()) {
                    const auto avatar = std::exchange(seat, *old).avatar;
                    seat.avatar = avatar;
                }
                wanted.push_back(std::move(seat));
            }
            if (in.left() || !valid(Member{.peer = member->peer, .account = member->account, .seats = wanted})) return false;
            const bool unique = room.oneOfEach();
            member->seats = std::move(wanted);
            if (!unique && room.oneOfEach()) reset(room);
        } else if (kind == kSay) {
            auto line = in.string(400);
            if (in.left()) return false;
            if (room.chat.size() == kHistory) room.chat.erase(room.chat.begin());
            room.chat.push_back({member->account, std::move(line)});
        } else return false;
        changed();
        return true;
    } catch (const FormatError&) {
        return false;
    }
}

std::vector<uint8_t> Lobby::cursors() const {
    Writer w;
    w.u8(kCursors);
    w.u64(movedFrom);
    w.u64(room.revision);
    w.u32(moved.size());
    for (const auto& [peer, slot] : moved) {
        const auto& seat = std::ranges::find(room.members, peer, &Member::peer)->seats[slot];
        w.u32(peer);
        w.u8(slot);
        w.u32(*seat.character);
        w.u8(seat.look);
    }
    return std::move(w.data);
}

void Lobby::flush() {
    if (!hosting()) return;
    std::vector<uint8_t> snapshot, few;
    for (auto& member : room.members) {
        if (member.peer == leader || sent[member.peer] == room.revision) continue;
        if (const auto it = launches.find(member.peer); it != launches.end()) {
            if (!link.send(member.peer, it->second, true)) continue;
            launches.erase(it);
            sent[member.peer] = room.matchRevision;
            if (room.revision == room.matchRevision) continue;
        }
        const bool cursor = !moved.empty() && sent[member.peer] == movedFrom;
        auto& packet = cursor ? few : snapshot;
        if (packet.empty()) packet = cursor ? cursors() : encode(room);
        if (link.send(member.peer, packet, true)) sent[member.peer] = room.revision;
    }
    moved.clear();
    movedFrom = room.revision;
}

}  // namespace rerun::online::lobby
