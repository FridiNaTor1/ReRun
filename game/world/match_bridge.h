#pragma once

#include "world/object.h"

namespace rerun::physics {
struct PackData;
}

namespace rerun::pita {
struct Level;
}

namespace rerun::world {

class Pack;

// The JG1 bridge has individual plank joints on Xbox and one curved
// frame in the later releases. The selected rules determine which.
void matchBridge(World& world, const pita::Level& file, bool ps2);
void deckContacts(physics::PackData& body);
void plankJoints(physics::PackData& body);
void addBridgeBend(Pack& pack);
void addRopeBridge(Pack& pack);

}  // namespace rerun::world
