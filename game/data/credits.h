#pragma once
// The names of the people who made the original, as its program lists them (0x2d660): read from the player's own copy.
#include <cstdint>
#include <string>
#include <vector>

#include "data/disc.h"

namespace rerun {

struct CreditsEntry {
    enum class Kind : uint8_t { Heading, Group, Task, Name, Picture };  // the original's numbers
    Kind kind = Kind::Name;
    std::string words;    // lines are parted by \n
    std::string picture;  // only of Kind::Picture: a texture of the menus' level
};

// Empty when the matching program is unavailable or its link layout is unknown.
std::vector<CreditsEntry> readCredits(const Disc& disc);

}  // namespace rerun
