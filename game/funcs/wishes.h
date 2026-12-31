#pragma once
#include <array>

#include "world/pack.h"

namespace rerun::funcs {

// What the driver of a car wants, for whatever moves it besides its wheels: water, wings. 0x1bda30. All 0 when nobody drives it
struct Wishes {
    float thrust = 0, turn = 0, pitch = 0, reverse = 0;  // +0, +8 (left is positive), +c, +10
    std::array<bool, 3> triggers{};                      // +16
    bool computer = false;                               // +19
};
Wishes wishesOf(world::Pack& pack);

}  // namespace rerun::funcs
