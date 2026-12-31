#pragma once
// Flag Rally layout differences, in arena coordinates (CORE.md). The goal
// and its separate sensor share x,y on Xbox. Keep edits to either level
// intact if the pair has already moved.
#include <array>
#include <string_view>

namespace rerun {

struct FlagGoalMove {
    float fromX, fromY;
    float x, y, z;
    std::array<std::string_view, 3> omit{};
};

// The two circles moved to other parts of the arena in the later games.
// Use HD Europe's placement for both. PS2 TR3 differs from HD by 1/32.
inline constexpr std::array kFlagGoalMoves{
    FlagGoalMove{17.375f, 21.21875f, 136.40625f, -61.34375f, 0,
                 {"cfTR3FFountain", "cfFountainDragon", "jhTR3FountainWater"}},  // TR3, Xbox
    FlagGoalMove{136.4375f, -61.3125f, 136.40625f, -61.34375f, 0},   // TR3, PS2
    FlagGoalMove{0, -91, -85.3125f, 48.9375f, 5},                    // SP3, Xbox
};

// The Xbox scoring sensor is separate from the animated circle. In
// Overdrive the sensor is at the root of that circle (HD Europe).
struct FlagTrigger {
    float fromX, fromY, fromZ;
    float x, y, z;
};
inline constexpr FlagTrigger kFlagTriggers[] = {
    {-149.75f, -25.5f, 51.125f, -149.78125f, -25.5f, 50.90625f}, // DS1
    {248, 58, 7.625f, 248, 58, 7},                               // DS2
    {61, -227, -24.8125f, 61, -227, -25.21875f},                 // DS4
    {-77.40625f, 58.9375f, 13.25f, -77.4375f, 58.9375f, 13.21875f},
    {-60.53125f, -3.84375f, 24.25f, -60.375f, -3.75f, 24.09375f},
    {270.4375f, -31.03125f, 47.375f, 270.4375f, -31.03125f, 47.5f},
    {-156, -112, 7.28125f, -156, -112, 7.25f},
    {-293.25f, -201.125f, 5, -293.28125f, -201.15625f, 5},
    {442.6875f, 155.90625f, -24.34375f, 442.6875f, 155.875f, -24.375f},
};

}  // namespace rerun
