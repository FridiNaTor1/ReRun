#pragma once
// The original's ten characters (0x285ea8, 0x14 bytes each) and what belongs to each. Everything names a character by its place in the disc's list
// (menu.txt, LevelData::characters), which begins with these in this order and may go on; what only the original's have is asked for here.
#include <array>
#include <cstdint>
#include <string_view>

namespace rerun::match {

using CharacterId = uint16_t;

struct Character {
    std::string_view batch;  // the car with its driver, as the level files call it
    uint8_t voice;           // number of the voice and the figure (0x744a0 has the way back)
    uint8_t weapon;          // the personal weapon
    int8_t world;            // -1: open from the start; else the world whose arenas open it, where the computer drives it too
};

constexpr std::array<Character, 10> kCharacters{{
    {"rh_Skully", 0, 0, -1},
    {"rh_BT", 2, 15, -1},
    {"rh_Shtumpy", 5, 11, -1},
    {"rh_Dominique", 1, 10, -1},
    {"rh_FowlMouth", 4, 28, -1},
    {"rh_KungPow", 3, 31, -1},
    {"rh_Chuck", 7, 19, 0},
    {"rh_Rodzilla", 6, 27, 1},
    {"rh_Wackula", 8, 26, 2},
    {"rh_Brain", 9, 22, 3},
}};
constexpr size_t kWorlds = 4, kArenasInWorld = 3;
// Boss Bash, the later versions' arena beside the four worlds: their list has it as the fourth of space
constexpr bool isBossBash(size_t world, size_t arena) { return world == 3 && arena == 3; }

}  // namespace rerun::match
