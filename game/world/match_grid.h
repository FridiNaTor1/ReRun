#pragma once

#include <span>
#include <vector>

#include "physics/body_data.h"
#include "world/object.h"

namespace rerun::pita {
struct Level;
}

namespace rerun::world {

class World;
class Pack;
// After collecting starts, before the random shuffle.
void matchGrid(World& world, std::span<Pack* const> cars, const pita::Level& file);

// Where a car stands that is made for the start, until it is given its place. The same with every edition's files.
void waitForStart(Pack& car, size_t character, bool later);

// Ours: for more cars than the arena has places some of our own behind them. With seven, or as many as there are places, nothing changes.
void addStarts(World& world, size_t cars);

// Ours, for the team events: so many groups of four places side by side, spread over the arena, in a race one behind the other from the grid. Fewer where there
// are no more. The first two of a group are its middle.
std::vector<std::vector<physics::Pose>> teamStarts(const World& world, size_t groups);
// The cars of a match with teams as they stand together, by their numbers in the match: a team, or four of it
std::vector<std::vector<size_t>> teamGroups(const World& world);

// The list shared by the opening, the scoreboard and the race controller.
std::vector<Ref<Pack>> startingCars(const World& world);

}  // namespace rerun::world
