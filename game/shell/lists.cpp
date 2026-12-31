#include "shell/lists.h"

#include <algorithm>
#include <array>

#include "io/text.h"
#include "match/characters.h"

namespace rerun::shell {
namespace {

// The same character slots in menu.txt have different car names on later discs.
struct Own {
    std::string_view box, call;
};
constexpr std::array<Own, match::kCharacters.size()> kOwn{{
    {"vi", "skully"}, {"bt", "bruno"}, {"sn", "shtump"}, {"dm", "dominique"}, {"fm", "fowlmouth"},
    {"fl", "flemming"}, {"ds", "whack"}, {"jg", "rodzilla"}, {"tr", "earl"}, {"sp", "brian"}
}};
// Places in CelText.txt
constexpr int kWeaponNames = 9, kArenaNames = 0x87, kNames = 0x97, kShortNames = 0xa1, kFilmNames = 0xab;
constexpr int kWeapons = 32;
// 0x285eb4: the opening, then the characters that are open from the start, then their finales
constexpr std::array<const char*, 13> kFilms{"CS_OPENING3", "CS_VII", "CS_BTI", "CS_SNI", "CS_DMI0", "CS_FMI1", "CS_FLI0",
                                             "CS_VIU0", "CS_BTU0", "CS_SNU1", "CS_DMU_fix0", "CS_FMU", "CS_FLU"};
constexpr size_t kWithFilms = 6;

}  // namespace

Lists::Lists(const Disc& disc, const Texts& texts) {
    for (const ArenaEntry& a : readArenas(disc)) {
        const auto number = static_cast<int>(arenas.size());
        // Of rh_ds1_arena, ds1: the later versions' lists name no picture of these (PS2 0x1277a0 goes by a table that says the same)
        const std::string own = disc.layout() == pita::Layout::Xbox ? a.picture.substr(0, 3) : lowerText(a.level).substr(std::min<size_t>(a.level.size(), 3), 3);
        if (match::isBossBash(a.world, a.place)) arenas.push_back({a.level, a.world, a.place, texts["boss_bash"], "shelllvlsel-icon-sp4gld", {}});
        else arenas.push_back({a.level, a.world, a.place, texts[kArenaNames + number], "shelllvlsel-icon-" + own, "plate-" + own.substr(0, 2) + "-"});
    }
    for (const CarEntry& car : readCars(disc)) {
        // PS2 0x136450 skips locked rows. Its trailing car has no profile unlock
        // or driver text. Keep it in LevelData for batches and old recordings.
        if (disc.layout() == pita::Layout::Overdrive && characters.size() == match::kCharacters.size()) break;
        const auto id = static_cast<int>(characters.size());
        ListedCharacter& c = characters.emplace_back();
        c.batch = car.batch, c.name = texts[kNames + id], c.shortName = texts[kShortNames + id], c.head = "charicon" + car.picture;
        if (characters.size() <= kOwn.size()) {
            const auto& own = kOwn[characters.size() - 1];
            c.box = std::string(own.box) + "col-b1";
            c.call = "interfacecarselect" + std::string(own.call);
        }
    }
    for (size_t i = 0; i < kFilms.size(); i++) {
        ListedFilm& film = films.emplace_back();
        film.file = kFilms[i], film.title = film.of = texts[kFilmNames + static_cast<int>(i)], film.finale = i > kWithFilms;
        film.picture = "piLaunch\\SaveGameLogo.tga";
        const size_t id = (i - 1) % kWithFilms;
        if (i == 0 || id >= characters.size()) continue;
        film.of = characters[id].name, film.picture = characters[id].head;
        if (film.finale) characters[id].finale = static_cast<int>(i);
    }
    for (int number = 0; number < kWeapons; number++) {
        const std::string& name = texts[kWeaponNames + number];
        const bool later = std::any_of(kLaterWeapons.begin(), kLaterWeapons.end(), [number](const LaterWeapon& w) { return w.number == number; });
        // The pictures weapon%denabled are on the disc and never asked for (0x18b80)
        const std::string picture = "weapon" + std::to_string(number);
        weapons.push_back({number, name, picture + "disabled", picture + "locked", later});
    }
}

std::string Lists::missingContent(const Texts& texts) const {
    std::string names = texts["boss_bash"];
    for (const ListedWeapon& weapon : weapons)
        if (weapon.later) names += ", " + weapon.name;
    return Texts::fill(texts["needs_later"], {names});
}

size_t Lists::worlds() const {
    size_t count = 0;
    for (const ListedArena& a : arenas) count = std::max(count, a.world + 1);
    return count;
}

size_t Lists::places(size_t world) const {
    size_t count = 0;
    for (const ListedArena& a : arenas)
        if (a.world == world) count = std::max(count, a.place + 1);
    return count;
}

const ListedArena* Lists::arena(size_t world, size_t place) const {
    const auto found = std::find_if(arenas.begin(), arenas.end(), [&](const ListedArena& a) { return a.world == world && a.place == place; });
    return found == arenas.end() ? nullptr : &*found;
}

}  // namespace rerun::shell
