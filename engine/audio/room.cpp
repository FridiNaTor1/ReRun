#include "audio/room.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rerun::audio {
namespace {

float times(float decibels) { return std::pow(10.0f, decibels / 20); }

// For low = in + dull * (low - in): what makes the highs at `turn` (radians a sample) `gain` times as loud as the lows
float dullness(float gain, float turn) {
    if (gain >= 1) return 0;
    const float g = gain * gain, c = std::cos(turn), a = 1 - g, b = 1 - g * c;
    return a <= 0 ? 0 : std::clamp((b - std::sqrt(std::max(0.0f, b * b - a * a))) / a, 0.0f, 0.9999f);
}

// Lengths that share no divisor, 27 to 84 ms: the echoes never fall on one another
constexpr std::array<float, 8> kMilliseconds{27.1f, 33.7f, 40.3f, 47.9f, 55.7f, 63.1f, 72.7f, 83.9f};
// When the first ones come, as parts of the time until the late ones, for the left and the right in turn
constexpr std::array<float, 6> kFirstAt{0, 0.13f, 0.31f, 0.47f, 0.68f, 0.89f};

}  // namespace

Room::Room(const RoomSound& sound, float rate) {
    const float turn = 2 * std::numbers::pi_v<float> * std::min(sound.highsAt / rate, 0.49f);
    const auto frames = [&](float seconds) { return static_cast<size_t>(std::max(0.0f, seconds) * rate); };
    before_.assign(frames(sound.firstDelay + sound.lateDelay) + 1, 0.0f);
    for (size_t i = 0; i < kFirst; i++) firstAt_[i] = frames(sound.firstDelay + sound.lateDelay * kFirstAt[i]);
    lateAt_ = frames(sound.firstDelay + sound.lateDelay);
    gain_ = times(sound.room);
    dull_ = dullness(times(sound.roomHighs), turn);
    firstGain_ = times(sound.first) / std::sqrt(static_cast<float>(kFirst) / 2);  // each ear gets every second one
    const float angle = std::clamp(sound.diffusion, 0.0f, 1.0f) * std::numbers::pi_v<float> / 4;
    cos_ = std::cos(angle), sin_ = std::sin(angle);
    for (size_t i = 0; i < kLines; i++) {
        Line& line = lines_[i];
        line.samples.assign(frames(kMilliseconds[i] / 1000) | 1, 0.0f);
        const float seconds = static_cast<float>(line.samples.size()) / rate;
        line.gain = times(-60 * seconds / std::max(0.1f, sound.decay));
        line.dull = dullness(times(-60 * seconds / std::max(0.1f, sound.decay) * (1 / std::max(0.1f, sound.highsDecay) - 1)), turn);
    }
    // How loud they are together is seen by sending one sample through: its echoes' energy shall be that of `late`
    double energy = 0;
    const size_t all = frames(sound.decay);
    for (size_t i = 0; i < all; i++) {
        const std::array<float, 2> back = step(i ? 0.0f : 1.0f);
        energy += (static_cast<double>(back[0]) * back[0] + static_cast<double>(back[1]) * back[1]) / 2;
    }
    if (energy > 0) lateGain_ = times(sound.late) / static_cast<float>(std::sqrt(energy));
    for (Line& line : lines_) std::fill(line.samples.begin(), line.samples.end(), 0.0f), line.at = 0, line.low = 0;
}

// Eight delays that feed one another through turns: nothing is lost there, only in `gain` and `dull`
std::array<float, 2> Room::step(float in) {
    std::array<float, kLines> v;
    for (size_t i = 0; i < kLines; i++) {
        Line& line = lines_[i];
        const float back = line.samples[line.at] * line.gain;
        line.low = back + line.dull * (line.low - back) + 1e-20f;  // no numbers too small for the processor
        v[i] = line.low;
    }
    const std::array<float, 2> out{v[0] - v[2] + v[4] - v[6], v[1] - v[3] + v[5] - v[7]};
    for (size_t wide = 1; wide < kLines; wide *= 2)
        for (size_t i = 0; i < kLines; i++) {
            if (i & wide) continue;
            const float a = v[i], b = v[i + wide];
            v[i] = cos_ * a - sin_ * b, v[i + wide] = sin_ * a + cos_ * b;
        }
    for (size_t i = 0; i < kLines; i++) {
        Line& line = lines_[i];
        line.samples[line.at] = v[(i + 1) % kLines] + in;
        if (++line.at == line.samples.size()) line.at = 0;
    }
    return out;
}

void Room::add(const float* in, float* out, int frames) {
    const size_t size = before_.size();
    for (int i = 0; i < frames; i++) {
        low_ = in[i] + dull_ * (low_ - in[i]) + 1e-20f;
        before_[at_] = low_ * gain_;
        const auto past = [&](size_t frame) { return before_[(at_ + size - frame) % size]; };
        std::array<float, 2> back = step(past(lateAt_) * lateGain_);
        for (size_t k = 0; k < kFirst; k++) back[k % 2] += past(firstAt_[k]) * firstGain_;
        out[2 * i] += back[0], out[2 * i + 1] += back[1];
        if (++at_ == size) at_ = 0;
    }
}

}  // namespace rerun::audio
