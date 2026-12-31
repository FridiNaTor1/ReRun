#include "sound/hearing.h"

#include <algorithm>
#include <cmath>

namespace rerun::sound {

// 1/128 or less is not heard, and nothing becomes louder than it is
float curve(float loudness) { return loudness > 0.0078125f ? std::min(loudness, 1.0f) : 0; }

// The library's least distance is a sixth of `nearest` (0x1eec5f), the rolloff 0.5 (0x1ef3a8), and there is no greatest distance
float overDistance(float distance, float nearest) {
    const float full = nearest / 3;
    return distance > full ? full / distance : 1;
}

Direction direction(std::span<const world::SeenCamera> ears, const physics::V3& place) {
    const world::SeenCamera* nearest = nullptr;
    double least = 0;
    for (const world::SeenCamera& camera : ears) {
        const physics::V3 way = camera.lookAt - place;
        const double square = physics::dot(way, way);
        if (!nearest || square < least) nearest = &camera, least = square;
    }
    Direction out;
    out.from = nearest ? physics::pointBack(nearest->place, place) : place;
    if (nearest) out.turn = nearest->place.turn;
    out.distance = static_cast<float>(std::sqrt(physics::dot(out.from, out.from)));
    return out;
}

// Only sounds with a place are heard by the room (0x24d887), each as loud as it is over the distance (0x25240b)
std::optional<audio::RoomSound> roomOf(uint32_t echo) {
    struct Kind {
        float highs, decay, highsDecay, first, firstDelay, late, lateDelay, diffusion;
    };
    static constexpr Kind kKinds[] = {
        // I3DL2's plain, forest, arena, mountains and hangar, a little changed
        {-20, 1.49f, 0.5f, -24.66f, 0.179f, -25.14f, 0.1f, 0.21f},      {-33, 1.49f, 0.54f, -25.6f, 0.162f, -6.13f, 0.088f, 0.79f},
        {-6.98f, 7.24f, 0.33f, -11.66f, 0.02f, 0.16f, 0.03f, 1},        {-25, 1.49f, 0.21f, -27.8f, 0.3f, -20.14f, 0.1f, 0.27f},
        {-10, 10.05f, 0.23f, -6.02f, 0.02f, 1.98f, 0.03f, 1},
    };
    if ((echo & 15) >= std::size(kKinds)) return {};
    const Kind& kind = kKinds[echo & 15];
    return audio::RoomSound{(static_cast<float>(echo >> 4) - 10) * 3, kind.highs, kind.decay, kind.highsDecay, kind.first, kind.firstDelay, kind.late, kind.lateDelay, kind.diffusion, 5000};
}

float doppler(const Direction& at, const physics::V3& speed) {
    constexpr double kSoundSpeed = 342;  // 0x259408
    if (!(at.distance > 0)) return 1;
    const double away = physics::dot(physics::rotateBack(at.turn, speed), at.from) / at.distance;
    return static_cast<float>(std::min(1 - std::clamp(away, 1 - kSoundSpeed, kSoundSpeed - 1) / kSoundSpeed, 10.0));
}

}  // namespace rerun::sound
