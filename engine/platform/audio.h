#pragma once
// The audio output device: SDL's audio thread pulls 48 kHz stereo float frames from a callback.
#include <cstdint>

namespace rerun::audio {
// frames: stereo frames to produce into `out` (2 * frames floats, interleaved L R). Called on the audio thread.
using MixerCallback = void (*)(float* out, int frames, void* user);
inline constexpr int kSampleRate = 48000;
bool open(MixerCallback mixer, void* user);  // false: no device (the game runs without sound)
void close();
bool isOpen();
const char* deviceDriver();
}  // namespace rerun::audio
