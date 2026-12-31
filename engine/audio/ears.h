#pragma once
// How a sound from a direction comes to two ears. The model of a round head by Brown and Duda (1998): the far ear hears it later and
// without its highs; what is behind sounds duller at both. The original gives this to the sound chip with a table of measured
// filters out of the console's library (0x2594c0), which is not used here. From that table is only how much duller it is behind.
#include <array>

#include "math/transform.h"

namespace rerun::audio {

// For one ear
struct Ear {
    float delay = 0;   // samples
    float highs = 1;   // what is left of the highs, 0.1 to 2: the head's shadow
    float behind = 1;  // the same for sounds from behind
};

// A low sound comes to both as loud as it is. `from`: ahead, left, up, of any length; without one it is in the middle of the head
std::array<Ear, 2> hear(const Vec3& from, float sampleRate);  // left, right

// The filters of an ear, sample by sample
class EarFilter {
public:
    explicit EarFilter(float sampleRate = 48000);
    float step(float in, float highs, float behind) {
        shadow_ += (in - shadow_) * shadowPart_;
        const float shaded = shadow_ + (in - shadow_) * highs;
        behind_ += (shaded - behind_) * behindPart_;
        return behind_ + (shaded - behind_) * behind;
    }

private:
    float shadowPart_, behindPart_;
    float shadow_ = 0, behind_ = 0;
};

}  // namespace rerun::audio
