#pragma once
// How loud, how high and from where a sound comes to the ears, by the original's rules
#include <cstdint>
#include <optional>
#include <span>

#include "audio/room.h"
#include "physics/space.h"
#include "world/picture.h"

namespace rerun::sound {

float curve(float loudness);                         // 0x1ee030: 0 to 1, and 0 for what is not heard at all
float overDistance(float distance, float nearest);   // 0x2528f9 with what 0x1eea50 gives it

// A place as the nearest camera has it: x ahead, y to the left, z up
struct Direction {
    physics::V3 from;
    float distance = 0;
    physics::Q4 turn;  // of the camera
};
Direction direction(std::span<const world::SeenCamera> ears, const physics::V3& place);  // 0x12b590, 0x1dc2a0

// SetReverb (0x1ef200) with one of the five rooms of 0x282cf0; none when the number means nothing
std::optional<audio::RoomSound> roomOf(uint32_t echo);

// 0x252c80: how much higher something sounds. `speed`: beside the ears' own, in the world
float doppler(const Direction& at, const physics::V3& speed);

}  // namespace rerun::sound
