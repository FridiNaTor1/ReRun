#pragma once
// The teams of a room, from the host's ready to the end of the match. The host draws them (teams.h) and everybody sees them in the seats.
#include <cstddef>
#include <cstdint>

namespace rerun::online::lobby {

struct State;

constexpr uint32_t kLotsShown = 3000;  // milliseconds that the teams are seen before the start, even when everybody is ready

// The cars of the match that would start now, those of the computers too
size_t carsOf(const State& room);
void clearLots(State& room);
// Draws them, or keeps them even when somebody has come or gone: as few as possible change the team, and rather somebody without friends in it
void drawLots(State& room, uint32_t seed);

}  // namespace rerun::online::lobby
