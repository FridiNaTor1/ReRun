#include "shell/profile.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdio>
#include <sstream>

#include "io/file.h"

namespace rerun::shell {
namespace {

uint64_t hash(std::string_view text) {  // FNV-1a
    uint64_t h = 0xcbf29ce484222325;
    for (const char c : text) h = (h ^ static_cast<uint8_t>(c)) * 0x100000001b3;
    return h;
}

struct OpeningName {
    uint64_t name;
    uint32_t arenas, characters, weapons, looks, films;  // set: opened, the arenas in all three modes
};
constexpr OpeningName kOpeningNames[] = {
    {0xe1b7c4cb689ba06a, 0x00000007, 0x040, 0x00080000, 0, 0x000}, {0xcd484307de153395, 0x00000700, 0x080, 0x08000000, 0, 0x000},
    {0x6b8dad6fb80ceb45, 0x00070000, 0x100, 0x04000000, 0, 0x000}, {0x9057052532249680, 0x07000000, 0x200, 0x00400000, 0, 0x000},
    {0x71e682810cc505a3, 0x0f0f0f0f, 0x3ff, 0xffffffff, 3, 0xfff}, {0xab3d7dc482db27a0, 0x0f0f0f0f, 0x3ff, 0xffffffff, 0, 0xfff},
    {0xa7856130f0541f8f, 0x00000000, 0x000, 0x0800d92c, 0, 0x000}, {0x42ef085ed7d68a85, 0x00000000, 0x000, 0x942904d1, 0, 0x000},
    {0x191350532c82f44e, 0x00000000, 0x000, 0x01400200, 0, 0x000}, {0x83a8898e1e0acc6b, 0x00000000, 0x000, 0x22020000, 0, 0x000},
    {0x95e7d5697e5d9a62, 0x00000000, 0x000, 0x9c488c01, 0, 0x000}, {0x2f4c4fa1ba17913a, 0x00000000, 0x000, 0x00000000, 2, 0x000},
    {0x89df0b0fc261176e, 0x00000000, 0x000, 0x00000000, 1, 0x000}, {0x65c6f58abb94378e, 0x00000000, 0x000, 0x00000000, 0, 0xfff},
};

constexpr const OpeningName& kEverything = kOpeningNames[4];

void open(Record& record, const OpeningName& what) {
    for (uint32_t& locked : record.lockedArenas) locked &= ~what.arenas;
    record.lockedWeapons &= ~what.weapons, record.lockedCharacters &= ~what.characters, record.lockedLooks &= ~what.looks;
    record.films |= what.films;
}

// HD 0x3817bc. Count each event separately, including the extra arena in Space.
int victories(const Record& record, size_t driver) {
    int total = 0;
    for (const uint32_t word : record.won[driver]) total += std::popcount(word);
    return total;
}

constexpr std::array<int, 4> kBossWeapons{29, 24, 20, 25};  // HD 0x381cf0, in world order

// Earlier profiles already offered all six introductions. The unused Xbox slot 1 was clear even on an empty record.
void upgrade(Record& record) {
    const Record fresh;
    for (size_t i = 0; i < record.lockedArenas.size(); i++) record.lockedArenas[i] &= fresh.lockedArenas[i];
    if (record.lockedWeapons) record.lockedWeapons |= 1u << 1;
    record.films |= 0x3f;
    for (size_t i = 0; i < record.won.size(); i++) {
        const int wins = victories(record, i);
        if (wins >= 6) record.lockedWeapons &= ~(1u << match::kCharacters[i].weapon);
        if (wins < 12) continue;
        if (i < 6) record.films |= 1u << (i + 6);
        else record.lockedWeapons &= ~(1u << kBossWeapons[i - 6]);
    }
}

}  // namespace

Record together(const std::vector<const Record*>& records) {
    if (records.empty()) return {};
    Record out = *records[0];
    for (const Record* r : records) {
        for (size_t mode = 0; mode < out.lockedArenas.size(); mode++) out.lockedArenas[mode] &= r->lockedArenas[mode];
        out.lockedWeapons &= r->lockedWeapons, out.lockedCharacters &= r->lockedCharacters, out.lockedLooks &= r->lockedLooks;
        out.films |= r->films;
        for (size_t c = 0; c < out.won.size(); c++)
            for (size_t mode = 0; mode < out.won[c].size(); mode++) out.won[c][mode] |= r->won[c][mode];
    }
    return out;
}

Record allOpen(Record record) {
    open(record, kEverything);
    return record;
}

bool openByName(std::string_view name, Record& record) {
    const uint64_t wanted = hash(name);
    for (const OpeningName& o : kOpeningNames) {
        if (o.name != wanted) continue;
        open(record, o);
        return true;
    }
    return false;
}

bool usualRules(pita::GameMode mode, const match::Rules& rules) {
    const match::Rules usual = match::Rules::usual(rules.set);
    if (rules.weaponsOff != usual.weaponsOff || !rules.computerCars) return false;
    switch (mode) {
        case pita::GameMode::Flags: return rules.overdrive() ? rules.flagPointsToWin == usual.flagPointsToWin : rules.secondsPerFlag == usual.secondsPerFlag;
        case pita::GameMode::Race: return rules.overdrive() ? rules.lapsToWin == usual.lapsToWin : rules.gatesToWin == usual.gatesToWin;
        case pita::GameMode::Smacks: return rules.smacksToWin == usual.smacksToWin;
    }
    return false;
}

bool opensThings(pita::GameMode mode, const match::Rules& rules, match::Difficulty firstPlayer) {
    return usualRules(mode, rules) && firstPlayer != match::Difficulty::ToonTraining;
}

std::vector<Opened> win(Record& record, const Won& won) {
    using Kind = Opened::Kind;
    std::vector<Opened> out;
    const bool boss = match::isBossBash(won.world, won.arena);
    if (!(boss || counts(won.world, won.arena)) || won.character >= record.won.size()) return out;
    const bool bossWas = record.arenaLocked(won.mode, 3, 3);
    const auto open = [](uint32_t& locked, int bit) {
        const bool was = locked >> bit & 1;
        locked &= ~(1u << bit);
        return was;
    };

    // HD 0x380ed4, 0x3811d0. Only a newly opened arena also opens another world. The fourth bit records a third win.
    auto& locks = record.lockedArenas[static_cast<size_t>(won.mode)];
    if (!boss && open(locks, arenaBit(won.world, won.arena + 1))) {
        if (won.arena + 1 < match::kArenasInWorld) {
            out.push_back({Kind::Arena, static_cast<int>(won.world * match::kArenasInWorld + won.arena + 1), won.mode});
            for (size_t world = match::kWorlds; world-- > 0;) {
                if (!open(locks, arenaBit(world, 0))) continue;
                out.push_back({Kind::Arena, static_cast<int>(world * match::kArenasInWorld), won.mode});
                break;
            }
        } else if (bossWas && !record.arenaLocked(won.mode, 3, 3)) out.push_back({Kind::Arena, kBossBash, won.mode});
    }

    // HD 0x381598: all nine wins in this world, even if the first arena was opened by another player.
    const int driver = 6 + static_cast<int>(won.world);
    if (record.worldWon(pita::GameMode::Flags, won.world) && record.worldWon(pita::GameMode::Race, won.world) &&
        record.worldWon(pita::GameMode::Smacks, won.world) && open(record.lockedCharacters, driver))
        out.push_back({Kind::Character, driver, won.mode});

    const auto weapon = [&](int number) {
        if (number >= 0 && number < 32 && open(record.lockedWeapons, number)) out.push_back({Kind::Weapon, number, won.mode});
    };
    auto& mine = record.won[won.character][static_cast<size_t>(won.mode)];
    const uint32_t bit = 1u << arenaBit(won.world, won.arena);
    if (!(mine & bit)) {
        mine |= bit;
        const int wins = victories(record, won.character);
        if (wins == 6) weapon(match::kCharacters[won.character].weapon);
        if (won.character < 6 && (wins == 3 || wins == 12)) {
            const int film = won.character + (wins == 3 ? 0 : 6);
            if (!(record.films & (1u << film))) out.push_back({Kind::Film, film, won.mode});
            record.films |= 1u << film;
        } else if (won.character >= 6 && wins == 12) weapon(kBossWeapons[won.character - 6]);
    }
    for (int number : won.arenaWeapons) weapon(number);
    return out;
}

// ---- Files: a line for each thing, `key value ...`; what is missing keeps its usual value

std::string write(const Profile& p) {
    std::ostringstream out;
    char hex[16];
    const auto bits = [&](uint32_t v) {
        std::snprintf(hex, sizeof hex, " %08x", v);
        return hex;
    };
    out << "rerun-profile 1\nprogress hd\nname " << p.name << "\navatar " << static_cast<int>(avatars::valid(p.avatar)) << "\ndifficulty " << static_cast<int>(p.difficulty) << "\narenas";
    for (const uint32_t v : p.record.lockedArenas) out << bits(v);
    out << "\nweapons" << bits(p.record.lockedWeapons) << "\ncharacters" << bits(p.record.lockedCharacters) << "\nlooks" << bits(p.record.lockedLooks) << "\nfilms"
        << bits(p.record.films) << '\n';
    for (size_t c = 0; c < p.record.won.size(); c++) {
        out << "won " << c;
        for (const uint32_t v : p.record.won[c]) out << bits(v);
        out << '\n';
    }
    const Settings& s = p.settings;
    out << "volumes " << s.music << ' ' << s.effects << ' ' << s.voices << "\nscreen " << s.screen << ' ' << s.screenRight << ' ' << s.screenDown
        << "\nvibration " << s.vibration << "\nbeside " << s.beside << "\nlook " << static_cast<int>(s.look)
        << "\ngoals " << p.rules.smacksToWin << ' ' << p.rules.gatesToWin << ' ' << p.rules.flagsAtStart << ' ' << p.rules.secondsPerFlag
        << "\novergoals " << p.rules.lapsToWin << ' ' << p.rules.flagPointsToWin << "\ncomputer-cars " << p.rules.computerCars;
    out << "\nrules " << (p.rules.overdrive() ? "overdrive" : "xbox");
    out << "\nview " << static_cast<int>(p.view) << "\nweapons-off";
    for (const uint32_t word : p.rules.weaponsOff.words()) out << bits(word);
    if (p.driver) out << "\ndriver " << *p.driver;
    if (!p.account.empty()) out << "\naccount-avatar " << static_cast<int>(p.accountAvatar) << "\naccount " << p.account;
    if (p.buttons) out << "\nbuttons " << input::wordOf(*p.buttons);
    out << "\nend\n";
    return out.str();
}

namespace {

// What no page would offer, from a damaged file or another program, goes back to the usual
void repair(Profile& p) {
    const auto within = [](float& value, float low, float high, float usual) {
        if (!(value >= low && value <= high)) value = usual;
    };
    Settings& s = p.settings;
    for (float* volume : {&s.music, &s.effects, &s.voices}) within(*volume, 0, 1, 0.5f);
    within(s.screen, 0.85f, 1, 1);
    const float aside = (1 - s.screen) * 0.5f + 0.001f;  // the file has six digits
    within(s.screenRight, -aside, aside, 0), within(s.screenDown, -aside, aside, 0);
    const match::MatchSetup trial{.level = "any", .rules = p.rules, .players = {{}}};
    if (!match::problem(trial, 1)) return;
    match::Rules usual = match::Rules::usual(p.rules.set);
    usual.computerCars = p.rules.computerCars, usual.weaponsOff = p.rules.weaponsOff;
    p.rules = usual;
}

}  // namespace

bool read(std::string_view text, Profile& out) {
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    std::string line;
    if (!std::getline(in, line) || line != "rerun-profile 1") return false;
    Profile p;
    bool hd = false, whole = false, ours = p.rules.set == match::RuleSet::Xbox;  // older files do not say whose goals they have
    while (std::getline(in, line)) {
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        std::string key;
        row >> key;
        const auto bits = [&](uint32_t& v) { row >> std::hex >> v >> std::dec; };
        if (key == "end") {
            whole = true;
            break;
        }
        if (key == "progress") hd = line == "progress hd";
        else if (key == "name") p.name = line.size() > 5 ? line.substr(5) : "";
        else if (key == "account") p.account = line.size() > 8 ? line.substr(8) : "";
        else if (key == "account-avatar") {
            int64_t number = 0;
            row >> number;
            p.accountAvatar = number > 0 ? avatars::valid(number) : 0;
        } else if (key == "avatar" || key == "icon") {  // icon: older files, which counted the first eight from 0 and had -1 for just playing
            int64_t number = 0;
            if (!(row >> number)) number = -1, row.clear();  // no number, or one that is far too large
            p.avatar = avatars::valid(key == "icon" && number <= 7 ? number + 1 : key == "icon" ? 0 : number);
        }
        else if (key == "difficulty") {
            int v = 1;
            row >> v;
            p.difficulty = static_cast<match::Difficulty>(std::clamp(v, 0, 2));
        } else if (key == "arenas")
            for (uint32_t& v : p.record.lockedArenas) bits(v);
        else if (key == "weapons") bits(p.record.lockedWeapons);
        else if (key == "characters") bits(p.record.lockedCharacters);
        else if (key == "looks") bits(p.record.lockedLooks);
        else if (key == "films") bits(p.record.films);
        else if (key == "won") {
            size_t c = 0;
            row >> c;
            if (c < p.record.won.size())
                for (uint32_t& v : p.record.won[c]) bits(v);
        } else if (key == "volumes") row >> p.settings.music >> p.settings.effects >> p.settings.voices;
        else if (key == "vibration") row >> p.settings.vibration;
        else if (key == "beside") row >> p.settings.beside;
        else if (key == "look") {
            int v = 0;
            row >> v;
            if (v >= 0 && v <= static_cast<int>(Look::Pencil)) p.settings.look = static_cast<Look>(v);
        }
        else if (key == "screen") row >> p.settings.screen >> p.settings.screenRight >> p.settings.screenDown;
        else if (key == "goals") row >> p.rules.smacksToWin >> p.rules.gatesToWin >> p.rules.flagsAtStart >> p.rules.secondsPerFlag;
        else if (key == "overgoals") row >> p.rules.lapsToWin >> p.rules.flagPointsToWin;
        else if (key == "computer-cars") row >> p.rules.computerCars;
        else if (key == "view") {
            int v = 1;
            row >> v;
            p.view = static_cast<match::CarView>(std::clamp(v, 0, match::kCarViews - 1));
        } else if (key == "driver") {
            match::CharacterId id = 0;
            row >> id;
            if (id < match::kCharacters.size()) p.driver = id;
        } else if (key == "buttons") {
            std::string family;
            row >> family;
            p.buttons = input::familyOf(family);  // of a later version of ours: as if none were chosen
        } else if (key == "rules") {
            std::string set;
            row >> set;
            if (set == "xbox" || set == "overdrive") p.rules.set = set == "xbox" ? match::RuleSet::Xbox : match::RuleSet::Overdrive, ours = true;
        } else if (key == "weapons-off") {  // 32 in a word, as many as there are
            std::vector<uint32_t> words;
            for (uint32_t word = 0; row >> std::ws, !row.eof() && (bits(word), row);) words.push_back(word);
            if (row.eof()) row.clear();
            p.rules.weaponsOff = match::NumberSet(std::move(words));
        }
        if (row.fail()) return false;
    }
    if (!whole || p.name.empty()) return false;
    if (!hd) upgrade(p.record);
    if (p.record.lookLocked(p.settings.look)) p.settings.look = Look::Cartoon;
    if (!ours) p.rules.smacksToWin = match::Rules::usual(p.rules.set).smacksToWin;  // other rules, other numbers
    repair(p);
    out = std::move(p);
    return true;
}

// Letters and digits as they are, everything else by its number
std::string fileName(std::string_view name) {
    std::string safe;
    for (const char c : name) {
        const auto b = static_cast<uint8_t>(c);
        if ((b >= '0' && b <= '9') || (b >= 'a' && b <= 'z')) safe += c;
        else {
            char hex[4];
            std::snprintf(hex, sizeof hex, "%c%02x", '_', b);
            safe += hex;
        }
    }
    return safe;
}

namespace {

std::string profileFileName(std::string_view name) { return fileName(name) + ".profile"; }

// Saving and deleting both go by the name in the file. It must point back to the file we read.
bool readProfile(const std::filesystem::path& path, Profile& out) {
    try {
        const std::vector<uint8_t> data = readFile(path);
        Profile p;
        if (!read({reinterpret_cast<const char*>(data.data()), data.size()}, p) || path.filename() != profileFileName(p.name)) return false;
        out = std::move(p);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

}  // namespace

std::filesystem::path Storage::file(std::string_view name) const { return folder_ / profileFileName(name); }

std::vector<Storage::Entry> Storage::list() const {
    std::vector<Entry> out;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(folder_, error)) {
        if (entry.path().extension() != ".profile") continue;
        Profile p;
        if (readProfile(entry.path(), p)) out.push_back({p.name, p.avatar, p.account});
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    return out;
}

bool Storage::has(std::string_view name) const {
    std::error_code error;
    return std::filesystem::exists(file(name), error);
}

bool Storage::load(std::string_view name, Profile& out) const { return readProfile(file(name), out); }

bool Storage::save(const Profile& profile) const {
    if (profile.name.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    const std::filesystem::path place = file(profile.name);
    std::filesystem::path fresh = place;
    fresh += ".new";
    const std::string text = write(profile);
    if (!writeFile(fresh, text.data(), text.size())) return false;
    std::filesystem::rename(fresh, place, error);
    return !error;
}

bool Storage::remove(std::string_view name) const {
    std::error_code error;
    return std::filesystem::remove(file(name), error);
}

}  // namespace rerun::shell
