#pragma once
// The arenas, characters and weapons that the menus offer. The original's come first, in its order and with its numbers; the lists
// have no fixed length. Only the original's own can be locked and count for what a profile has won (profile.h), so whatever stands
// after them is open and opens nothing.
#include <string>
#include <vector>

#include "data/menu_lists.h"
#include "data/texts.h"

namespace rerun::shell {

struct ListedArena {
    std::string level;
    size_t world = 0, place = 0;
    std::string name;
    std::string icon;   // picture on the arenas' page
    std::string plate;  // its world's plate there: shelllvlsel, a g if it is golden, this, the number of the piece
};

struct ListedCharacter {
    std::string batch;
    std::string name, shortName;
    int finale = -1;  // in films; -1: it has none
    std::string head;  // picture
    std::string box;   // picture behind it at the character select
    std::string call;  // sound when it is chosen
};

struct ListedWeapon {
    int number = 0;  // as in match::Rules::weaponsOff
    std::string name;
    std::string open, locked;  // pictures
    bool later = false;
};

struct ListedFilm {
    std::string file;   // the .cut on the disc
    std::string title;
    std::string of;     // whom it is about; the opening: its title
    std::string picture;
    bool finale = false;  // seen from the progress page, once it is won
};

struct Lists {
    std::vector<ListedArena> arenas;
    std::vector<ListedCharacter> characters;  // by match::CharacterId
    std::vector<ListedWeapon> weapons;
    std::vector<ListedFilm> films;  // the opening, one of each character, their finales

    Lists() = default;
    Lists(const Disc& disc, const Texts& texts);

    std::string missingContent(const Texts& texts) const;
    size_t worlds() const;
    size_t places(size_t world) const;
    const ListedArena* arena(size_t world, size_t place) const;  // null: there is none
};

}  // namespace rerun::shell
