#pragma once
// Where a voice of the mixer takes its samples from.
#include <cstdint>
#include <memory>
#include <vector>

#include "formats/wave.h"

namespace rerun::audio {

class Samples {
public:
    virtual ~Samples() = default;
    // `count` frames from `first` on, interleaved, 1 is full. Several voices may read at once, and none reads past the end
    virtual void read(size_t first, size_t count, float* out) const = 0;

    uint32_t channels = 1, rate = 0;
    size_t frames = 0;
    double seconds() const { return rate ? static_cast<double>(frames) / rate : 0; }
};

std::shared_ptr<const Samples> samplesOf(Wave wave);
// An Xbox ADPCM file as it is, unpacked while it plays: a piece of music takes 60 MB else
std::shared_ptr<const Samples> samplesOf(std::vector<uint8_t> xboxAdpcm);

}  // namespace rerun::audio
