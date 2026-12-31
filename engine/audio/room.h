#pragma once
// What the walls of a room send back: a few single echoes, then many that fade away. Told as I3DL2 tells it (Interactive 3D Audio
// Rendering Guidelines, level 2), which is what the console's library takes; how it is made is ours
#include <array>
#include <cstddef>
#include <vector>

namespace rerun::audio {

struct RoomSound {
    float room = -100;             // dB: all of it
    float roomHighs = 0;           // dB more, at highsAt
    float decay = 1.49f;           // seconds until the late echoes are 60 dB less
    float highsDecay = 0.83f;      // of that, at highsAt
    float first = -100;            // dB beside `room`: the first echoes together
    float firstDelay = 0.007f;     // seconds until the first of them
    float late = -100;             // dB beside `room`: the late ones together
    float lateDelay = 0.011f;      // seconds from the first to the late ones
    float diffusion = 1;           // how soon they are too many to be told apart
    float highsAt = 5000;          // Hz
};

class Room {
public:
    Room(const RoomSound& sound, float rate);
    // Adds what comes back of `in` to two channels
    void add(const float* in, float* out, int frames);

private:
    static constexpr size_t kLines = 8, kFirst = 6;
    struct Line {
        std::vector<float> samples;
        size_t at = 0;
        float gain = 0, dull = 0, low = 0;
    };
    std::array<float, 2> step(float in);

    std::vector<float> before_;   // what has not come back yet
    size_t at_ = 0;
    std::array<size_t, kFirst> firstAt_{};
    float firstGain_ = 0;
    size_t lateAt_ = 0;
    float lateGain_ = 1;
    std::array<Line, kLines> lines_;
    float cos_ = 1, sin_ = 0;
    float dull_ = 0, low_ = 0, gain_ = 0;
};

}  // namespace rerun::audio
