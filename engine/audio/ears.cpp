#include "audio/ears.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rerun::audio {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kHead = 0.0875f;  // its radius
constexpr float kSoundSpeed = 343;
// Mean of the table's filters over 4 to 15 kHz: what comes from behind has 10 dB less than what comes from ahead
constexpr float kBehind = 0.32f;
constexpr float kBehindFrom = 3000;  // Hz

float part(float hertz, float rate) { return 1 - std::exp(-2 * kPi * hertz / rate); }

}  // namespace

std::array<Ear, 2> hear(const Vec3& from, float sampleRate) {
    std::array<Ear, 2> out;
    const float far = length(from);
    if (!(far > 1e-4f)) return out;
    const float left = std::clamp(from[1] / far, -1.0f, 1.0f), ahead = from[0] / far;
    for (size_t e = 0; e < 2; e++) {
        const float toEar = e ? -left : left;
        const float angle = std::acos(toEar);  // from the ear's own direction
        out[e].highs = 1.05f + 0.95f * std::cos(angle / (150 * kPi / 180) * kPi);
        // Around the head to the far ear; the near one is the measure
        const float side = std::asin(std::max(0.0f, -toEar));
        out[e].delay = kHead / kSoundSpeed * (side + std::sin(side)) * sampleRate;
        out[e].behind = ahead < 0 ? 1 + ahead * (1 - kBehind) : 1;
    }
    return out;
}

// The shadow begins at the frequency that goes round the head, c / (2 pi a), times two
EarFilter::EarFilter(float sampleRate) : shadowPart_(part(kSoundSpeed / (kPi * kHead), sampleRate)), behindPart_(part(kBehindFrom, sampleRate)) {}

}  // namespace rerun::audio
