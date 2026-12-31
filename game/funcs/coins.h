#pragma once
// 52 Pickup: coins of 1, 5 and 10 cents stand about the arena, a car keeps what it picks up and throws some of it away when it is hurt; who has
// 52 cents wins. The later versions have all of that in their programs, but no place of any arena takes a coin.
#include <vector>

#include "funcs/match_parts.h"

namespace rerun::world::coins {

// Ours, in cents. The program's `startingCoinValue` is 300 (PS2 0x361620), for a mode that never ran: with that much about, seven computers were
// done in half a minute. So it starts with less and grows, by two every four seconds, which also ends a match in which everybody robs everybody
constexpr int kAtStart = 80, kAtMost = 240, kMore = 2;

// PS2 0x201a00: a car has so many cents now. Places, what it is worth to the computers, and the end
void count(World& world, Pack& car, int cents);
// PS2 0x200050 with 1. Ours: at each place one of each kind beside each other, and again until all are out
void layOut(Func& controller, FlagSpawner& list, const std::vector<Weak<Func>>& places);
// PS2 0x200050 with 0
void throwOut(Func& controller, FlagSpawner& list, int cents, Pack& loser, const physics::V3& from);
// Ours: sees that there are `cents` again. Money that fell out of the arena or that nobody fetches comes back at a place, a few coins every four
// seconds. The program has nothing of the kind and could run out of it
void bringBack(Func& controller, FlagSpawner& list, const std::vector<Weak<Func>>& places, int cents);

// For who follows another machine's match: the coin that is born there as `event`; null when that is no coin, or this pack has none
Pack* received(Pack& source, std::string_view event, const physics::Pose& at, const physics::Motion& speed);

}  // namespace rerun::world::coins
