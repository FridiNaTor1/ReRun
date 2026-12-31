#pragma once
// What a player gets for something: every class that kills has its number in this list (0x27e4d0; the program has it once for each file that uses it)
#include <array>
#include <cstdint>

namespace rerun::funcs {

inline int pointsFor(int32_t scoreId) {
    static constexpr std::array<int8_t, 62> points{0,  1, 13, 15, 8,  14, 3, 18, 0, 14, 12, 13, 5, 8,  13, 10, 5, 9, 15, 10, 5,
                                                   0,  15, 15, 12, 12, 10, 10, 17, 18, 4, 10, 0, 16, 7, 40, 2, 2, 2, 30, 5, 40,
                                                   10, 5, 12, 5,  5,  5,  5, 5,  8, 12, 10, 5, 5, 18, 10, 12, 25, 10, 8, 12};
    return scoreId >= 0 && scoreId < static_cast<int32_t>(points.size()) ? points[static_cast<size_t>(scoreId)] : 0;
}

}  // namespace rerun::funcs
