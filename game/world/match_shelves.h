#pragma once

#include <cstdint>

namespace rerun::pita {
struct Level;
}

namespace rerun::world {

class Pack;
class World;
void matchShelves(World& world, const pita::Level& file, uint32_t arena, bool ps2);
void setPersonalShelf(Pack& pack, bool personal);
bool personalShelf(const Pack& pack);

}  // namespace rerun::world
