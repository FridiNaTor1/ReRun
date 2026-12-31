#pragma once
// What the pictures of a running match take, and how old the inputs are that they show. Not a part of the game: --measure
#include <functional>

#include "play/pace.h"

namespace rerun::play {

class RunningMatch;

struct Measure {
    int pictures = 0;
    int rate = 240;      // of them a second, by the clock
    Steps steps = Steps::Choose;
};

struct Measured {
    std::function<void(bool here)> step;  // begins one, RunningMatch::begin()
    std::function<bool()> working, ready;
    std::function<const RunningMatch&()> arrive;  // ends it and writes down what it draws
    std::function<void(float between)> show;
};

bool measure(const Measured& match, const Measure& how);  // false: no picture could be drawn

}  // namespace rerun::play
