#pragma once
// The two lists that the menus go by, in smallFiles.dat: the arenas (levels.txt) and the cars (menu.txt).
#include <cstddef>
#include <string>
#include <vector>

#include "data/disc.h"

namespace rerun {

struct ArenaEntry {
    std::string level;    // dw_DS1_Arena
    size_t world = 0;     // 0 desert, 1 jungle, 2 Transylvania, 3 space
    size_t place = 0;     // in its world, from 0: the order in which they open
    std::string picture;  // ds1arena
};
std::vector<ArenaEntry> readArenas(const Disc& disc);

struct CarEntry {
    std::string batch;    // rh_Skully
    std::string picture;  // violet
};
std::vector<CarEntry> readCars(const Disc& disc);

}  // namespace rerun
