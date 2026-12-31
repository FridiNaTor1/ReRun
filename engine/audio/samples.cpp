#include "audio/samples.h"

#include <algorithm>

namespace rerun::audio {
namespace {

constexpr float kFull = 1.0f / 32768;

class Whole final : public Samples {
public:
    explicit Whole(Wave wave) : samples_(std::move(wave.samples)) { channels = wave.channels, rate = wave.rate, frames = channels ? samples_.size() / channels : 0; }
    void read(size_t first, size_t count, float* out) const override {
        const int16_t* from = samples_.data() + first * channels;
        for (size_t i = 0; i < count * channels; i++) out[i] = static_cast<float>(from[i]) * kFull;
    }

private:
    std::vector<int16_t> samples_;
};

class Packed final : public Samples {
public:
    explicit Packed(std::vector<uint8_t> file) : file_(std::move(file)), start_(0) {
        const XboxAdpcm music = XboxAdpcm::read(file_);
        start_ = music.start;
        // The file may be shorter than it says
        const size_t there = (file_.size() - start_) / (XboxAdpcm::kBlockBytes * music.channels);
        channels = music.channels, rate = music.rate, frames = std::min(music.blocks, there) * XboxAdpcm::kBlockFrames;
    }
    void read(size_t first, size_t count, float* out) const override {
        if (!count) return;
        const size_t block = first / XboxAdpcm::kBlockFrames, end = (first + count - 1) / XboxAdpcm::kBlockFrames + 1;
        const size_t bytes = XboxAdpcm::kBlockBytes * channels;
        const Wave wave = decodeXboxAdpcm(Bytes(file_).subspan(start_ + block * bytes, (end - block) * bytes), channels, rate);
        const int16_t* from = wave.samples.data() + (first - block * XboxAdpcm::kBlockFrames) * channels;
        for (size_t i = 0; i < count * channels; i++) out[i] = static_cast<float>(from[i]) * kFull;
    }

private:
    std::vector<uint8_t> file_;
    size_t start_;
};

}  // namespace

std::shared_ptr<const Samples> samplesOf(Wave wave) { return std::make_shared<Whole>(std::move(wave)); }
std::shared_ptr<const Samples> samplesOf(std::vector<uint8_t> xboxAdpcm) { return std::make_shared<Packed>(std::move(xboxAdpcm)); }

}  // namespace rerun::audio
