#pragma once
// The two motors of a pad, as the original drives them (0x1f1ad0, 0x1f19f0, 0x1f2020; its records 0x2cb348 + pad * 0xc4)
#include <cstdint>
#include <span>
#include <vector>

#include "match/match.h"
#include "shell/bindings.h"
#include "world/world.h"

namespace rerun::play {

class Rumble {
public:
    // 0x1f1ad0. A shake gives way to one of the same or a higher rank only. `now`: milliseconds of any clock that never goes back
    void ask(uint8_t rank, float strong, float weak, float seconds, uint32_t now);
    void step(uint32_t now);  // 0x1f2020: ends what has lasted long enough
    void stop();              // 0x1f1a70: when a page opens and when the match is left

    uint16_t strong() const { return strong_; }  // of 0xffff
    uint16_t weak() const { return weak_; }
    uint8_t rank() const { return rank_; }
    uint32_t until() const { return until_; }

private:
    static constexpr uint32_t kNever = 0xffffffff;
    uint16_t strong_ = 0, weak_ = 0;
    uint32_t until_ = kNever;
    uint8_t rank_ = 0;
};

// The pads of this machine's players in a match. Whoever plays the match again from a recording, or watches a demonstration, has no such thing
class Motors {
public:
    void begin();  // a match: 0x2bdf10 is 0 then, so a pad shakes from the start; not one that only lies beside the keyboard
    // After each step of the match, `seconds` of it are over. `wanted`: the player's own setting (0x2b4ccf)
    void step(std::span<const world::Shaken> shaken, std::span<const match::Seat> seats, const shell::ControlSettings& settings, bool wanted, float seconds);
    void look();   // once a picture: ends what is over
    void stop();

private:
    struct Pad {
        Rumble rumble;
        float touched = 0;  // seconds of the match
        uint16_t strong = 0, weak = 0;
        uint32_t until = 0;  // what the pad was told
    };
    void tell();
    std::vector<Pad> pads_;  // beside input::pads()
    bool byKeys_ = false;
};

}  // namespace rerun::play
