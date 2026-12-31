#pragma once
// Both the later mine layer and the Xbox projectile launcher use this release under Overdrive.
#include "funcs/weapon.h"

namespace rerun::funcs {

world::Pack* loadMineRound(Weapon& layer, std::string_view batch, const physics::V3& place);
void releaseMine(Weapon& layer, world::Pack& mine, std::string_view batch);

}  // namespace rerun::funcs
