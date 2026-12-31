#pragma once
// Cars made flat by something heavy, and dents
#include "world/pack.h"

namespace rerun::funcs {

// Keep the wreck flat while the driver returns to the arena independently.
world::Ref<world::Pack> flattenWreck(world::Pack& victim, world::Pack& by);
bool springInFlight(const world::Pack& car);

// 0x1a49e0: squeezes a pack that somebody drives along whichever of its own axes `way` goes most, for so long; then it swells, is thrown upright, and
// 0.675 s later has its shapes again. That is damage 3 from `by`, with `cause`. False: it is flat already, or cannot bend
bool flatten(world::Pack& pack, const physics::V3& way, float seconds, world::Pack* by, world::Object* cause, int points);

// 0x1a3f70: a dent on the side that looks to `from`; it stays pressed for so long and has damage 2 until it is out again. With `points`, damage 1 and
// at once none from `by` where it is flat or small already. False: that, or it cannot bend
bool dent(world::Pack& pack, const physics::V3& from, float seconds, world::Pack* by, world::Object* cause, int points);

}  // namespace rerun::funcs
