#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "world/object.h"

namespace rerun::pita {
struct Instance;
struct Level;
struct Pack;
}

namespace rerun::world {

class Pack;

// HD gate bases in grid units. The small gate posts follow local x,
// the large gate posts local z. Both crossbars run along local y.
struct GridPose {
    int16_t x, y, z;
    uint32_t turn;
};

struct SceneryTurn {
    int16_t x, y, z;
    uint8_t round;
    uint32_t xbox, hd;
};

void matchTurns(Pack& pack, std::span<const SceneryTurn> turns, bool later);

bool inArena(const World& world, std::string_view place);

// Only for unlinked root instances found in the local arena.
Ref<Pack> copyArenaRoot(World& world, const pita::Level& file, const pita::Instance& item);
Ref<Pack> extraInstance(World& world, const pita::Level& file, const pita::Pack& data);
void templeScenery(World& world, const pita::Level& file, bool ps2);
void originalGround(World& world);
void originalFlock(World& world, const pita::Level& file);
void originalTarget(World& world, const pita::Level& file);
void originalBossBash(World& world, const pita::Level& file);
void junkyardScenery(World& world, const pita::Level& file);
void spaceportScenery(World& world, const pita::Level& file, bool xbox, bool ps2);
void rocketScenery(World& world, const pita::Level& file, bool xbox, bool ps2);
void launchSolids(World& world, bool xbox);
void launchRoad(World& world, const pita::Level& file);
void castleScenery(World& world, const pita::Level& file, bool xbox);
void castleRamp(World& world, const pita::Level& file);
void matchCastle(World& world, const pita::Level& file, bool xbox, bool ps2);
void graveyardScenery(World& world, const pita::Level& file, bool xbox);
void matchGraveyard(World& world, const pita::Level& file, bool xbox, bool ps2);
void mansionScenery(World& world, const pita::Level& file, bool xbox);
void matchMansion(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchLaunch(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchRocket(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchSpaceport(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchJunkyard(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchRailway(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchCanyon(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchTemple(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchRopeCourse(World& world, const pita::Level& file, bool xbox, bool ps2);
void matchJungle(World& world, const pita::Level& file, bool xbox, bool ps2);

}  // namespace rerun::world
