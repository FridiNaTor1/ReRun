#pragma once
// What the launchers have in common (jh_SimpleLauncher, jh_TargetedLauncher): who comes fast enough and from the right side
#include "world/world.h"

namespace rerun::funcs {

struct Approach {
    bool towards = false;   // only the speed towards the launcher counts
    bool byPlace = false;   // the angle is that of the way to the launcher, not of the speed
    bool flat = false;      // without height
};
double speedAt(const world::Func& launcher, const world::Pack& comes, const Approach& how);
double angleAt(const world::Func& launcher, const world::Pack& comes, const Approach& how);  // to the launcher's x axis; radians

// 0x4f920: a car's driver has no hold on it for so long, or only until it stands on something
void loseHold(const world::Pack& pack, double seconds, bool untilGround);

}  // namespace rerun::funcs
