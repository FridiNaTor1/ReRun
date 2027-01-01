#include "world/match_grid.h"

#include <algorithm>
#include <utility>

#include "data/disc.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/match_layout.h"
#include "world/match_routes.h"
#include "world/match_shelves.h"
#include "world/world.h"

#include <zlib.h>  // last: on some systems it makes `far` a macro

namespace rerun::world {
namespace {

struct Change {
    int16_t x, y, z;
    uint8_t round;
    uint32_t xboxTurn, hdTurn;
    uint8_t character;
};

struct Grid {
    uint32_t xbox, hd, ps2;  // CRC of the level file
    std::array<std::span<const Change>, pita::kGameModes> modes;
    std::array<size_t, pita::kGameModes> markers;
};

#include "world/grid_changes.inc"

void apply(World& world, std::span<Pack* const> cars, const Grid& grid, bool ps2) {
    auto& places = world.startPlaces;
    const auto mode = static_cast<size_t>(world.setup.mode);
    const auto changes = grid.modes.at(mode);
    const bool later = world.setup.rules.overdrive();
    if (places.size() != (later ? changes.size() : grid.markers[mode])) return;
    // TR2 Flags and TR3 Flags and Smacks have one fewer marker.
    // Their extra Xbox place is relative to the last HD marker.
    places.resize(later ? grid.markers[mode] : changes.size(), places.back());
    for (size_t i = 0; i < places.size(); ++i) {
        const auto& change = changes[i];
        auto& pose = places[i].place;
        if (ps2)
            for (int k = 0; k < 3; ++k)
                if (change.round & (1u << k)) pose.position[k] -= 0.03125;
        const double unit = later ? 0.03125 : -0.03125;
        pose.position += physics::V3{change.x * unit, change.y * unit, change.z * unit};
        pose.turn = physics::Q4(pita::arenaTurn(later ? change.hdTurn : change.xboxTurn, later));
        if (!later) physics::turnBy(pose.turn, {});  // initial settle of a free car joint
    }

    // The later packs classify these as hazards. Only Xbox rules count them in chooseStart.
    for (const auto& pack : world.level->packs) {
        const auto& name = pack->shared->name();
        if ((name == "cfGenericWinnerCircleANIM0" || name == "cfSP1KRadarsmall" || name == "dptornado11") &&
            pack->shared->hazard == (later ? 0 : 2))
            pack->shared->hazard = later ? 2 : 0;
    }
    for (size_t i = 0; i < world.players.size(); ++i)
        waitForStart(*world.players[i].car, world.setup.players[i].character, later);
    // placeCars visits the original grid backwards and keeps the
    // first car seen for each character. The later roster follows it.
    size_t next = 0;
    for (auto at = changes.begin(); at != changes.end() && next < cars.size(); ++at) {
        if (std::find_if(changes.begin(), at, [&](const Change& c) { return c.character == at->character; }) != at) continue;
        Pack& car = *cars[next++];
        if (later) waitForStart(car, at->character, true);
        else car.setPlace(places[static_cast<size_t>(at - changes.begin())].place, false);
    }
}

// Boss Bash on PS2 has the same shelf of Transylvania twice in one place. HD dropped the second.
void singleShelf(World& world) {
    auto& roots = world.level->packs;
    bool found = false;
    std::erase_if(roots, [&](const Ref<Pack>& p) {
        if (!sameText(p->shared->name(), "dwWeaponFactoryTR") || p->body->place.position.x != -287.8125) return false;
        return std::exchange(found, true);
    });
}

}  // namespace

// Before the first choice, Xbox drivers are on the unshuffled grid.
// Later drivers wait where their own batch was made, generally at zero.
void waitForStart(Pack& car, size_t character, bool later) {
    physics::V3 at;
    if (later) {
        if (character == 4) at = {-0.5625, 0.125, -0.25};
        if (character == 8) at = {-1.46875, -0.03125, 1.125};
    }
    car.setPlace({at, {}}, false);
}

void matchGrid(World& world, std::span<Pack* const> cars, const pita::Level& file) {
    if (world.startPlaces.empty()) return;
    const auto bytes = world.data().file("rtd/" + world.setup.level + ".drl");
    if (!bytes) return;
    const auto crc = crc32(0, bytes->data(), static_cast<uInt>(bytes->size()));
    if (crc == 0x6ac74c7fu) singleShelf(world);
    if (inArena(world, "SP4")) {
        if (!world.setup.rules.overdrive()) originalBossBash(world, file);
        return;
    }
    for (const auto& grid : kGrids) {
        const bool xbox = crc == grid.xbox;
        if (!xbox && crc != grid.hd && crc != grid.ps2) continue;
        const bool later = world.setup.rules.overdrive();
        if (xbox && !later) return;
        if (grid.xbox == 0xf0b55c9fu) matchCastle(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x2aab0186u) matchGraveyard(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x3588d294u) matchMansion(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x328352acu) matchLaunch(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x4549228eu) matchRocket(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0xb0620bc9u) matchSpaceport(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x7ee8a927u) matchJunkyard(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x342f4e38u) matchTemple(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x4433b472u) matchRailway(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x51fdc898u) matchCanyon(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x6c931e1cu) matchRopeCourse(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x574430a6u) matchJungle(world, file, xbox, crc == grid.ps2);
        if (grid.xbox == 0x328352acu && (!later || crc != grid.hd) && world.setup.mode != pita::GameMode::Race)
            matchSpaceFlags(world, file, xbox);
        if (xbox == later) {
            apply(world, cars, grid, crc == grid.ps2);
            matchShelves(world, file, grid.xbox, crc == grid.ps2);
        }
        return;
    }
}

}  // namespace rerun::world
