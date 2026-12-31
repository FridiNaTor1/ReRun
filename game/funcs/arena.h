#pragma once
// What the functions of the arenas' things have in common.
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "physics/space.h"
#include "world/world.h"

namespace rerun::funcs {

// The kind of shape (+0e of it) that a sensor with this number listens to; below 0 to any. 0xb2100
inline bool isSensor(int32_t sensor, const physics::Contact& contact) {  // any other number is an ordinary shape
    // A reshaped solid can have a different type from its source
    // (the JG2 bridge trigger is made from one of the boards).
    const auto type = contact.form && contact.form->source == contact.shape ? contact.form->type : contact.shape->byte(0x0e);
    return type == (sensor >= 1 && sensor <= 3 ? static_cast<uint8_t>(sensor + 3) : uint8_t{0});
}
inline bool sensorHears(int32_t sensor, const physics::Contact& contact) { return sensor < 0 || isSensor(sensor, contact); }

// To the nearest whole number, of two equally near ones to the even one: what the processor does with fistp
inline int whole(double number) { return static_cast<int>(std::lrint(number)); }
// The same place in a later version, whose processors cut the fraction off
inline int whole(const world::World& world, double number) { return world.setup.rules.overdrive() ? static_cast<int>(number) : whole(number); }

// Pushes against how fast a frame moves, a part of its speed in a second along each axis of the world. 0x10b910
void dampen(physics::Space& space, physics::Frame& frame, const physics::V3& linear, const physics::V3& angular);
// Turns it until its z axis goes along `up`. 0x10bb50
void turnUp(physics::Space& space, physics::Frame& frame, const physics::V3& up, float strength);

// Around what is drawn of a frame and of its own ones below, along its axes (l1_frame +b8)
const physics::Box& boxOf(const world::Frame& frame);
physics::f32 sizeOf(const world::Pack& pack);  // l1_pack +4c (0x181d50): the mean half length of the root's
// The same around a whole pack with all that hangs on it, as long as nothing in it moves or bends: along the axes of what it all hangs on. 0x17f1b0
void edgesAtRest(const world::Pack& pack, physics::V3& low, physics::V3& high);  // 0x17f1b0
physics::Box boxAtRest(const world::Pack& pack);

// What a wreck or a hit counts, by the number that a pack has for it (m1_killScoreId, m1_hitScoreId). Each class has the table for itself: 0x27ec10,
// 0x27d848, 0x27db80. The original reads what lies behind it for other numbers
inline int points(int32_t id) {
    constexpr uint8_t kPoints[62] = {0,  1,  13, 15, 8,  14, 3, 18, 0, 14, 12, 13, 5,  8, 13, 10, 5,  9, 15, 10, 5, 0, 15, 15, 12, 12, 10, 10, 17, 18, 4,
                                     10, 0,  16, 7,  40, 2,  2, 2,  30, 5, 40, 10, 5,  12, 5, 5,  5,  5, 5,  8,  12, 10, 5,  5,  18, 10, 12, 25, 10, 8, 12};
    return id >= 0 && id < 62 ? kPoints[id] : 0;
}

// jh_LevelFlasher as others use it: the arena's light for so many seconds, and out for so many; 0: until told otherwise
struct LevelFlasher {
    virtual void light(float seconds) = 0;  // vtable +20
    virtual void dark(float seconds) = 0;   // vtable +24
protected:
    ~LevelFlasher() = default;
};

// The function that marks a pack as the target with these numbers (jh_DumbTarget), below 0 any: the first in the world. 0x107500
world::Func* findTarget(const world::World& world, int32_t group, int32_t number);
// All packs in the world whose first such function has these numbers. 0x1078e0
std::vector<world::Pack*> findTargets(const world::World& world, int32_t group, int32_t number);
// Group and number of a pack's own first such function
std::optional<std::pair<int32_t, int32_t>> targetNumbers(const world::Pack& pack);

void showKeyFrames(world::Pack& pack, int32_t which);  // 0x10c840: of its key frames those with this number, 0 to 4, and no others

}  // namespace rerun::funcs
