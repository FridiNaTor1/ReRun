#pragma once
// The original's one generator (0x2bd8fc; 0x165d0, mostly inlined). Everything in the game takes its numbers from it,
// also the integrator between two iterations, so the order of taking is part of the game. Drawing has one of its own
// here: with pictures between the steps it would otherwise change the game.
#include <cstdint>

namespace rerun::world {

class Random {
public:
    explicit Random(uint32_t seed = 0) : state_(seed) {}

    // 0 to 32767
    uint32_t next() {
        state_ = state_ * 0x343fd + 0x269ec3;
        return state_ >> 17;
    }
    uint32_t below(uint32_t n) { return next() % n; }  // 0x165f0

    uint32_t state() const { return state_; }
    void set(uint32_t state) { state_ = state; }

private:
    uint32_t state_;
};

}  // namespace rerun::world
