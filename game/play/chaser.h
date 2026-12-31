#pragma once
// Holds the pad of a hidden run, so that a match comes to its end without anybody: it goes where the player's arrow points, else after the
// nearest car, fires all the time, and backs out when it is stuck. It only reads the picture, like a player does. No part of the game.
#include "match/input.h"
#include "world/picture.h"

namespace rerun::play {

class Chaser {
public:
    match::PlayerInput drive(const world::Picture& picture, uint32_t player);

private:
    int stuck_ = 0, backs_ = 0, steps_ = 0;
    float side_ = 1;
};

}  // namespace rerun::play
