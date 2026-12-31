#pragma once

namespace rerun::pita {
struct Level;
}

namespace rerun::world {

class Pack;
void matchPodCamera(Pack& pack, int id, bool lap, bool later);
class World;
void matchSpaceFlags(World& world, const pita::Level& file, bool xbox);
void matchRoutes(Pack& pack, bool overdrive);

}  // namespace rerun::world
