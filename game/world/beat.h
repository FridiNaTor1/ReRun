#pragma once
// The beat of the music (0x1f0750). It is part of the game: cars bob to it, and that moves their bodies (0x1a10b0).
// The original counts it from the clock since the music's first block went to the sound card, and scales it by the music's
// loudness. Here it is counted in steps, at the loudness that the original starts with; the sound follows, never leads.
#include <cstdint>
#include <optional>
#include <string_view>

#include "data/beat_marks.h"

namespace rerun::world {

class StateHash;

class Beat {
public:
    // The marks and the name must live as long as the music plays. `seconds`: the piece's length. While another piece plays this one waits for its end
    // (0x1ee2f0, 0x1f0520); the last one that came begins again and again
    void start(const BeatMarks& marks, double seconds, std::string_view name, uint32_t step);
    void endPiece(uint32_t step);  // 0x1ef3b0: now, and the one that waits begins
    void stop();
    void goOn(uint32_t steps) { start_ -= steps; }  // while the match stood still, but not the music
    void step(uint32_t step, bool later = false);  // later: where no marks are left it goes on at their pace

    float count() const { return count_; }        // 0x2cb330: beats since the start, with their part
    float strength() const { return strength_; }  // 0x2cb334
    bool playing() const { return playing_; }     // 0x2cb341
    bool struck() const { return struck_; }       // 0x2cb340: a new beat began in this step
    bool pulse() const { return pulse_ != 0; }  // PS2 0x32e482, four steps from the early beat
    unsigned pulses() const { return pulse_; }  // its number: 4 on the beat, then 3, 2, 1
    unsigned halves() const { return static_cast<uint8_t>(half_); }  // 0x32e485
    unsigned sway() const { return (static_cast<unsigned>(half_) >> 1) & 3; }  // 0x32e485
    bool evenOffbeat() const { return offbeat_ && !odd_; }  // HD 0x134b08
    float perSecond() const { return perSecond_; }  // 0x2cb338
    float seconds() const { return static_cast<float>(1.0 / static_cast<double>(perSecond_)); }  // 0x2cb33c: of a beat

    // 0x2b49e0: of the scene, 1.5 in the opening. The strength goes with it, as 0.5 for `musicVolume` (0x2b49d4) times 2 is 1
    void setLoudness(float loudness) { loudness_ = loudness; }

    // For a match beside the original's, whose beat goes by the sound card's clock: this is what the next step hears
    struct Heard {
        float count = 0, strength = 0, perSecond = 2.5f;
        bool struck = false, playing = false;
    };
    void hear(const Heard& heard) { heard_ = heard; }

    // What plays, for the ears: the piece (none: empty), the step in which it began and how loud the scene has it
    std::string_view piece() const { return now_.name; }
    uint32_t since() const { return start_; }
    float loudness() const { return loudness_; }

    void state(StateHash&, bool overdrive) const;

private:
    struct Piece {
        const BeatMarks* marks = nullptr;
        double seconds = 0;
        std::string_view name;
    };
    void begin(const Piece& piece, uint32_t step);
    void laterBeat(float count);

    Piece now_, wanted_;
    float loudness_ = 1;
    uint32_t start_ = 0;
    size_t next_ = 0;  // 0x2cb314: first mark that has not come yet
    float count_ = 0, strength_ = 0, perSecond_ = 2.5f;
    bool playing_ = false, struck_ = false;
    int32_t whole_ = 0, half_ = 0;
    bool odd_ = false, offbeat_ = false;
    uint8_t pulse_ = 0;
    std::optional<Heard> heard_;
};

}  // namespace rerun::world
