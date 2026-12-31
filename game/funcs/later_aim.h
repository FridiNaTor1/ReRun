#pragma once
// How the weapons of the later versions aim. All addresses in here are the HD version's (PS3, Europe)
#include "world/pack.h"

namespace rerun::funcs {

// HD 0x2afcec. Only a computer shooting at a human gets a horizontal aiming error.
void adjustAim(physics::V3& way, const world::Pack& by, const world::Pack& at);

struct Shot {
    physics::V3 way;      // length 1
    double seconds = 0;   // until it is there
};

// 0x2afa40: which way to shoot from there, going with `own`, to hit the middle of `at` while both move; a computer misses a player a little unless
// it is good. `by`: the car that shoots
Shot shotAt(const world::Pack& by, const physics::V3& from, const physics::V3& own, const world::Pack& at, double speed);

// 0x2afe08: the same for what falls on its way: its speed without `own`
physics::V3 throwAt(const world::Pack& by, const physics::V3& from, const physics::V3& own, const world::Pack& at, double speed);
physics::V3 throwAt(const world::Pack& by, const physics::V3& from, const physics::V3& own, const world::Pack& at, const physics::V3& theirs, double speed);

// 0x2b0220: `way`, but not farther than 30 degrees from `ahead`
physics::V3 notFarFrom(const physics::V3& ahead, const physics::V3& way);

}  // namespace rerun::funcs
