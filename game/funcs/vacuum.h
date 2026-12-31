#pragma once
// In the later versions both the woodchipper and the vacuum pull and eject a car the same way.
#include "funcs/weapon.h"

namespace rerun::funcs {

struct VacuumShared : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string rearTube;                                       // +60
    float shrinkTime = 0.5;                                     // +68
    float time = 0, least = 0, pullTime = 1;                    // +6c to +74: seconds that it runs; shortest run; to get in, and out again
    world::MessageList drawnIn, spatOut, started, stopped;      // +78 to +90
    void load(world::Fields& f) override;
};

bool chipCar(Weapon& chipper, world::Pack& victim);

world::Func* makeVacuum(world::World& world);

}  // namespace rerun::funcs
