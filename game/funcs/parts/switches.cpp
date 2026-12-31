#include "funcs/switches.h"

#include <vector>

#include "world/message.h"

namespace rerun::funcs {

void switchSlot(world::Pack& pack, uint8_t slot, bool on) {
    const world::Ref<world::SetSwitch> message = new world::SetSwitch(pack.world);
    message->value = on;
    std::vector<world::Pack*> all;
    pack.allPacks(all);
    const std::vector<world::Ref<world::Pack>> packs(all.begin(), all.end());
    for (const world::Ref<world::Pack>& p : packs) {
        const std::vector<world::Ref<world::Func>> funcs = p->funcs;
        for (const world::Ref<world::Func>& func : funcs)
            if (func->slot == slot) func->receive(*message, {});
    }
}

}  // namespace rerun::funcs
