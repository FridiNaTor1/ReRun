#pragma once
// The pictures that players can stand under: one number for the profiles, the network and every edition. A number keeps its picture for
// ever; new ones only follow at the end.
#include <array>
#include <cstdint>
#include <string_view>

namespace rerun::avatars {

struct Avatar {
    std::string_view picture;  // a texture that every edition has
    int driver = -1;           // or the head of this one in the list of characters, whose texture has another name on each disc
};

constexpr uint8_t kUsual = 1;  // the first; 0 is never one

inline constexpr std::array kAll{
    // 1 to 8: the original's pictures of saved games
    Avatar{"shellsavegame0"}, Avatar{"shellsavegame1"}, Avatar{"shellsavegame2"}, Avatar{"shellsavegame3"},
    Avatar{"shellsavegame4"}, Avatar{"shellsavegame5"}, Avatar{"shellsavegame6"}, Avatar{"shellsavegame7"},
    // 9 to 18: Violet, Bruno, Sinder, Dominique, Fowl Mouth, Flemming, Whack Angus, T. Wrecks, Count Earl, Brian
    Avatar{{}, 0}, Avatar{{}, 1}, Avatar{{}, 2}, Avatar{{}, 3}, Avatar{{}, 4},
    Avatar{{}, 5}, Avatar{{}, 6}, Avatar{{}, 7}, Avatar{{}, 8}, Avatar{{}, 9},
};
static_assert(kAll.size() < 256);

// Any number, from a file or from somebody else's machine: one that there is, else the usual one
constexpr uint8_t valid(int64_t number) { return number >= 1 && number <= static_cast<int64_t>(kAll.size()) ? static_cast<uint8_t>(number) : kUsual; }
constexpr const Avatar& of(int64_t number) { return kAll[valid(number) - 1u]; }

}  // namespace rerun::avatars
