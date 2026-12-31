#pragma once
// Sounds of the game: RIFF files (.xwv, the music's .xma) with 16 bit, 8 bit or Xbox ADPCM samples, unpacked to 16 bit.
#include <cstdint>
#include <vector>

#include "io/byte_reader.h"

namespace rerun {

struct Wave {
    uint32_t channels = 0;
    uint32_t rate = 0;
    std::vector<int16_t> samples;  // interleaved

    size_t frames() const { return channels ? samples.size() / channels : 0; }
};

Wave readWave(Bytes file);

// Overdrive has mono ADPCM in a companion bank and 12-byte references in the PIX.
Wave decodePs2Adpcm(Bytes data, uint32_t rate);
Wave readPss(Bytes reference, Bytes bank);
double vagSeconds(Bytes header, uint64_t fileSize);
double vorbisSeconds(Bytes file);

// GameCube. A sound is mono DSP ADPCM behind the chip's own numbers: a header of 60 bytes, in the speech of 64
Wave readDsp(Bytes file, size_t header = 60);
// Its music is what the drive plays by itself: 48000 Hz, two channels, blocks of 32 bytes without any header
Wave decodeDtk(Bytes data);

// Blocks of 36 bytes per channel: a first sample and 64 steps of 4 bits, of which the console plays 64 samples
Wave decodeXboxAdpcm(Bytes data, uint32_t channels, uint32_t rate);

// An Xbox ADPCM file that is unpacked bit by bit: every block stands for itself
struct XboxAdpcm {
    static constexpr size_t kBlockBytes = 36, kBlockFrames = 64;
    uint32_t channels = 0, rate = 0;
    size_t start = 0, blocks = 0;  // where the first one is in the file, and how many there are

    static XboxAdpcm read(Bytes beginning);  // the file's first bytes are enough
    size_t frames() const { return blocks * kBlockFrames; }
    double seconds() const { return static_cast<double>(frames()) / rate; }
};

// A 16 bit PCM RIFF file, for listening to a sound outside the game
std::vector<uint8_t> writeWav(const Wave& wave);

}  // namespace rerun
