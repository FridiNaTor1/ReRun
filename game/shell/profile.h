#pragma once
// What a player has: the locks, the arenas won, the options that go with it (the original's record 0x2bf700, its saved
// variables 0x19fb0), one file for each profile. And what a match opens (rh_winController 0x744a0).
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "data/avatars.h"
#include "match/match.h"
#include "prompts/family.h"

namespace rerun::shell {

enum class Look : uint8_t { Cartoon, Plastic, Pencil };  // what draws the picture; the locks count from Plastic = bit 0

// Of the machine, but saved with each profile, as the original does it: who loads a profile gets its volumes
struct Settings {
    float music = 0.5f, effects = 0.5f, voices = 0.5f;
    bool vibration = true;
    bool beside = true;  // on a wide screen two players sit beside each other (HD's), else one above the other
    Look look = Look::Cartoon;
    float screen = 1;                       // 0.85 to 1: how much of the picture's width and height is used (0x2a26e4)
    float screenRight = 0, screenDown = 0;  // away from the middle, parts of width and height

    bool operator==(const Settings&) const = default;
};

// The record is the original's, with its numbers: its twelve arenas, ten characters and thirty-two weapons can be locked and won.
// Whatever a list has beyond them is open.
constexpr bool counts(size_t world, size_t arena) { return world < match::kWorlds && arena < match::kArenasInWorld; }
constexpr int arenaBit(size_t world, size_t arena) { return static_cast<int>(world * 8 + arena); }  // both from 0 (0x72c00)

struct Record {
    // A set bit: locked, or won, or seen
    // HD 0x271660, PS2 0x1a5fc0. Flags starts in Transylvania and Space, Race in Jungle and Transylvania, Smacks in Desert and Jungle.
    std::array<uint32_t, pita::kGameModes> lockedArenas{0xfefeffff, 0xfffefeff, 0xfffffefe};
    uint32_t lockedWeapons = 0xff7fffff;     // 23 is the place of the personal weapon
    uint32_t lockedCharacters = 0xffffffc0;
    uint32_t lockedLooks = 0xf;
    uint32_t films = 0;                      // 0–5 introductions, 6–11 finales
    std::array<std::array<uint32_t, pita::kGameModes>, match::kCharacters.size()> won{};

    bool arenaLocked(pita::GameMode mode, size_t world, size_t arena) const {
        const uint32_t locked = lockedArenas[static_cast<size_t>(mode)];
        if (match::isBossBash(world, arena)) return locked & 0x0f0f0f0f;  // PS2 0x127ba0, HD 0x338658: open when all twelve are won in this event
        return counts(world, arena) && locked >> arenaBit(world, arena) & 1;
    }
    // Its icon is gold then. (The PS2 goes by the lock bit after its own, 0x129000; the Xbox's record starts with that one clear)
    bool bossBashWon(pita::GameMode mode) const {
        return std::any_of(won.begin(), won.end(), [mode](const auto& of) { return of[static_cast<size_t>(mode)] >> arenaBit(3, 3) & 1; });
    }
    bool characterLocked(match::CharacterId id) const { return id < won.size() && lockedCharacters >> id & 1; }
    bool weaponLocked(int number) const { return number < 32 && lockedWeapons >> number & 1; }
    bool lookLocked(Look look) const { return look != Look::Cartoon && lockedLooks >> (static_cast<int>(look) - 1) & 1; }
    bool worldWon(pita::GameMode mode, size_t world) const {
        return world < match::kWorlds && !(lockedArenas[static_cast<size_t>(mode)] & (0xeu << arenaBit(world, 0)));
    }

    bool operator==(const Record&) const = default;
};

// Locked for all of them: that is what is locked in a match and on the pages after the character select (0x3c0e0)
Record together(const std::vector<const Record*>& records);

struct Profile {
    std::string name;  // UTF-8; empty: just playing, nothing is saved
    uint8_t avatar = avatars::kUsual;  // data/avatars.h
    std::string account;               // of WarriorSpy, which this profile goes with
    uint8_t accountAvatar = 0;         // the picture that both had last; 0: not compared yet
    match::Difficulty difficulty = match::Difficulty::ToonPro;
    Record record;
    Settings settings;
    match::Rules rules;
    match::CarView view = match::CarView::Usual;
    std::optional<match::CharacterId> driver;  // the last one taken online
    std::optional<input::Family> buttons;  // whose the pages show this player; none: of what he holds

    bool operator==(const Profile&) const = default;
};

// Everything open that the original can open, as its own name for that does (0x24240); what was won stays as it is
Record allOpen(Record record);
// Names that open something when a profile is made with them (0x24240); false: an ordinary name
bool openByName(std::string_view name, Record& record);

// ---- After a match

constexpr int kBossBash = 12;  // its number in the list of arenas

struct Opened {
    enum class Kind : uint8_t { Look, Weapon, Arena, Character, Film } kind;
    int number = 0;                              // look 0 Plastic, weapon, world * 3 + arena (kBossBash), character, film bit
    pita::GameMode mode = pita::GameMode::Smacks;  // of the arena or the event
};

struct Won {
    pita::GameMode mode = pita::GameMode::Smacks;
    size_t world = 0, arena = 0;
    match::CharacterId character = 0;
    std::vector<int> arenaWeapons;  // the arena's own that were locked for all when it began
};

// 0x18edf0: only a match with the usual rules opens anything
// Whether the players choose between the two: as soon as the game has what the later versions brought (match.h)
constexpr bool kChoosesRuleSet = match::kUsualRuleSet == match::RuleSet::Overdrive;
bool opensThings(pita::GameMode mode, const match::Rules& rules, match::Difficulty firstPlayer);
bool usualRules(pita::GameMode mode, const match::Rules& rules);
// Puts into the record what the winner gets, and says what is new, in the order in which the original shows it
std::vector<Opened> win(Record& record, const Won& won);

// ---- Files

// A profile's name as a file's, without its ending: any name, on any system
std::string fileName(std::string_view name);

class Storage {
public:
    explicit Storage(std::filesystem::path folder) : folder_(std::move(folder)) {}

    const std::filesystem::path& folder() const { return folder_; }

    struct Entry {
        std::string name;
        uint8_t avatar = avatars::kUsual;
        std::string account;
    };
    std::vector<Entry> list() const;  // by name; files that do not read are left out, and left alone
    bool load(std::string_view name, Profile& out) const;
    bool save(const Profile& profile) const;  // a new file first, then it takes the old one's place
    bool remove(std::string_view name) const;
    bool has(std::string_view name) const;

private:
    std::filesystem::path file(std::string_view name) const;
    std::filesystem::path folder_;
};

std::string write(const Profile& profile);
bool read(std::string_view text, Profile& out);

}  // namespace rerun::shell
