#pragma once
// What a hard blow does to the camera of the car that gave it
#include "world/pack.h"

namespace rerun::funcs {

// 0x12be90: jerks the camera that follows the pack about for a twelfth of a second; not the demonstration's
void joltCamera(world::Pack& pack);

}  // namespace rerun::funcs
