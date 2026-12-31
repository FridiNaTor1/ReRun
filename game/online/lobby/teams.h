#pragma once
// Who plays with whom in a match of teams, the same on every machine.
#include <cstdint>
#include <span>
#include <vector>

namespace rerun::online::lobby {

// `groups`: for each player the number of those that it came with, 0 for nobody. `cars` counts the computers too, and the teams differ
// by one car at most. A group is a team or a part of one; when it is larger it fills several, each with nearly as many of it.
// Everything else is by lot. Returns for each player its team, from 1.
std::vector<uint8_t> divide(std::span<const uint32_t> groups, size_t cars, size_t teams, uint32_t seed);

}  // namespace rerun::online::lobby
