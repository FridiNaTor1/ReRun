#include "io/text.h"
#include "world/match_layout.h"
#include "world/scenery_hull.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using Corner = SceneryHull::Corner;

#include "world/junkyard_ground.inc"
#include "world/rocket_ground.inc"

const SceneryHull kJunkyardGround(50), kIslandGround(50, 0.5);

}  // namespace

// The later games cut the solid ground of DS4 and SP2 into other pieces, and a wheel feels every seam. A match by the original rules
// or with the original content has the original's pieces, whatever is installed. Both tables were read from both Xbox discs. The
// vertices that they start from are the same on PS2 and HD.
void originalGround(World& world) {
    const bool junkyard = inArena(world, "DS4");
    for (const auto& pack : world.level->packs) {
        if (!sameText(pack->shared->name(), junkyard ? "dwDS4Terrain" : "dwSP2Terrain")) continue;
        const auto* mesh = pack->shared->data.mesh;
        if (!mesh || mesh->vertices.size() != (junkyard ? 6832u : 3212u)) throw FormatError("unexpected later ground");
        std::vector<physics::Shape> shapes;
        if (junkyard) kJunkyardGround.append(shapes, *mesh, kJunkyard, kJunkyardPieces);
        else kIslandGround.append(shapes, *mesh, kIslands, kIslandsPieces);
        world.space->reshape(*pack->root().body, std::move(shapes));
        return;
    }
    throw FormatError("missing ground");
}

}  // namespace rerun::world
