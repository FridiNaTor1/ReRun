#pragma once

#include "pita/pack.h"

namespace rerun::pita {

// For Overdrive matches only. Preserve the original packed coordinates
// for edition comparisons and other rules.
Level readOverdriveArena(Bytes file, const PackFinder& packs);
Level readOverdriveBatch(Bytes file, const PackFinder& packs);

// Turn stored on a level instance, also used for differences between starting grids. The later versions leave out more of its low bits.
Quat arenaTurn(uint32_t packed, bool later);

}  // namespace rerun::pita
