#pragma once
#include "world/pack.h"

namespace rerun::funcs {

// 0x17f1d0: every function with that slot in the pack and all that hangs on it gets rtm_set_switch
void switchSlot(world::Pack& pack, uint8_t slot, bool on);

}  // namespace rerun::funcs
