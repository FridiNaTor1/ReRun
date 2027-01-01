#pragma once

#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "data/avatars.h"
#include "match/match.h"
#include "online/lobby/series.h"
#include "online/net/link.h"

namespace rerun::online::lobby {

constexpr size_t kPhoneLimit = 16;
constexpr uint8_t kUsualCapacity = match::kCarsAtLeast;
constexpr size_t kUniqueLimit = match::kCharacters.size();
constexpr size_t kLocalSeats = 4;  // pads at one machine
constexpr uint16_t kCountdown = 10000;  // milliseconds from the host's ready to the start
constexpr uint8_t kTeams = match::kMostTeams;

struct Settings {
    std::string version, content, hash, arena;
    pita::GameMode mode = pita::GameMode::Smacks;
    match::Variant variant = match::Variant::Usual;
    match::Rules rules = match::Rules::usual(match::RuleSet::Overdrive);
    uint16_t characters = match::kCharacters.size();
    uint8_t capacity = kUsualCapacity;
    bool unique = true, password = false;
    bool sameEditionOnly = false;
    match::Difficulty difficulty = match::Difficulty::ToonPro;  // the host's choice, for everybody
    uint8_t series = 0;  // a single match, else the area (from 1) whose three arenas follow each other
    bool operator==(const Settings&) const = default;
};

struct Seat {
    std::string name;
    std::optional<match::CharacterId> character;  // while not ready: the one under the cursor
    uint8_t look = 0;
    bool ready = false;
    uint8_t avatar = avatars::kUsual;
    uint8_t team = 0;  // by lot, else from 1
    bool operator==(const Seat&) const = default;
};

struct Member {
    Peer peer;
    std::string account;  // verified staging-room name
    std::vector<Seat> seats;
    bool phone = false, waiting = false;
    std::string edition;  // installed source: xbox, ps2 or ps3
    bool watching = false;
    std::string content, hash;  // installed set and digest, even after host migration
    uint8_t group = 0;  // friends who came together have the same, from 1
    bool operator==(const Member&) const = default;
};

struct Line {
    std::string account, text;
    bool operator==(const Line&) const = default;
};

struct State {
    uint64_t revision = 0, settingsRevision = 0;
    Settings settings;
    std::vector<Member> members;  // oldest first, host at the front
    std::vector<std::string> banned;
    std::vector<Line> chat;
    bool running = false;
    uint64_t matchRevision = 0;
    uint32_t seed = 1;
    bool opening = true;
    uint8_t round = 0;       // of a series, kDecider for the level that decides
    match::Tournament table;  // of the levels before this one
    bool borrowed = false;    // a room for the original's content, whose last level alone has the later one
    uint16_t countdown = 0;  // milliseconds to the start; 0: nobody counts
    size_t players() const;
    bool oneOfEach() const;
    bool allReady() const;
    bool hostReady() const;  // the first seat of the host's machine
    bool follows(Peer id) const;
    // The caller supplies the order of the available characters.
    std::vector<match::CharacterId> computers(std::span<const match::CharacterId> order) const;
    bool operator==(const State&) const = default;
};

enum class Admission { Joined, NotHost, Invalid, Banned, Password, Version, Content, Phone, Full, Duplicate, Edition, BossBash, Weapons };

// Content names describe the set selected for the match. The edition
// identifies the source files and is independent of that selection.
bool covers(std::string_view installed, std::string_view required);
// The Xbox discs write dw_DS2_Arena, the later ones rh_ds2_arena
bool sameArena(std::string_view a, std::string_view b);
std::string_view reason(Admission refusal);

class Lobby {
public:
    Lobby(Link& link, Peer host);
    Lobby(Link& link, Member host, Settings settings);

    const State& state() const { return room; }
    Peer host() const { return leader; }
    // Staging chat verifies the password. Neither the password nor its digest is replicated.
    // Supply Chat::members() so slow route negotiation cannot change the next host.
    Admission admit(Member who, std::string_view version, std::string_view content, std::string_view hash, bool passwordVerified,
                    std::span<const std::string> staging = {});
    // Across a link, the account and password check come from staging alone.
    bool requestJoin(std::string_view version, std::string_view content, std::string_view hash,
                     const std::vector<std::string>& names, bool phone, std::string_view edition = {},
                     std::span<const uint8_t> avatars = {});
    static bool joinRequest(const Message& message);
    Admission admit(const Message& message, const std::map<Peer, std::string>& connected, std::span<const std::string> staging);
    std::optional<Admission> refusal() const { return denied; }
    // The content may change with the rest, as long as everybody in the room has it.
    bool configure(Settings settings);
    // The first member that lacks the content, if any.
    const Member* without(std::string_view content) const;
    // The host's: places kept for these accounts, and who came together
    void hold(std::vector<std::string> names) { held = std::move(names); }
    void group(const std::map<std::string, uint8_t>& groups);
    bool running(bool on, uint32_t seed = 1, bool opening = true);
    // The next level of a running series, or the same once more, for those who are in the table. Whoever has lost the
    // connection and is back drives again; whoever came later still waits.
    bool next(match::Tournament table, uint32_t seed);
    bool watch(bool on);
    // Everybody at this machine, before a match. Who keeps the name keeps the choice.
    bool seats(const std::vector<std::string>& names, std::span<const uint8_t> avatars = {});
    bool ban(Peer id);
    void departed(Peer id);  // confirmed by staging membership, including the loss of the host

    // Guest return value reports whether the request was queued. Only a snapshot confirms a change.
    bool choose(uint8_t slot, match::CharacterId character, uint8_t look, bool ready);
    bool say(std::string_view text);
    bool accept(const Message& message);
    // The host's ready starts the countdown and taking it back stops it.
    // True for the host when the match is due: everybody is ready, or the
    // time is over. settle() then makes those ready who are not yet.
    bool advance(uint32_t elapsedMs);
    void settle();
    bool hovered() const { return !moved.empty(); }  // since the last flush, and nothing else
    void flush();  // after a batch of changes and when a full link can take more

private:
    Link& link;
    Peer leader;
    State room;
    std::optional<Admission> denied;
    std::vector<std::string> held;
    bool awaitingHostSnapshot = false;
    // Not everybody learns at the same moment that the host has gone. What a member says meanwhile to its next host, or as the next
    // host, waits until this machine knows it as well
    std::map<Peer, std::vector<std::vector<uint8_t>>> early;
    void keep(const Message& message);
    std::map<Peer, uint64_t> sent;
    std::map<Peer, std::vector<uint8_t>> launches;
    // Seats whose cursor alone moved since this revision. They go out
    // as a few bytes, a snapshot of a full room has several thousand.
    std::set<std::pair<Peer, uint8_t>> moved;
    uint64_t movedFrom = 0;
    bool expired = false;
    uint32_t lotsSeen = 0;  // milliseconds since the teams were drawn
    std::vector<uint8_t> cursors() const;
    bool hosting() const { return link.self() == leader; }
    bool submit(std::vector<uint8_t> bytes);
    void changed();
    void count(uint16_t left);
    void launch(uint32_t seed);
    void endSeries();
};

}  // namespace rerun::online::lobby
