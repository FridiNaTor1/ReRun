#pragma once
#include "world/world.h"

namespace rerun::world {

// The destination of the first driver's Flag Rally order in the opening.
Pack* flagCircle(Pack& car);
// Whether the computer in this car takes its flags there at all
bool bringsFlags(const Pack& car);

// The later editions keep one order on a screen pack for all drivers
// (PS2 0x35c390 and 0x35c4b0). Give each its own route and timers.
template<class State, class Prepare>
void giveOrders(Level& level, std::string_view name, Prepare prepare) {
    for (const Ref<Pack>& holder : level.packs) {
        if (holder->kind() != 7) continue;
        const auto* order = dynamic_cast<const State*>(holder->find(name, false));
        if (!order) continue;
        const auto give = [&](const Ref<Pack>& car) {
            if (car->kind() != 6 || car->find(name, false)) return;
            const Ref<State> own = new State(car->world);
            own->shared = order->shared;
            own->frame = &car->root();
            own->begins = order->begins;
            own->ends = order->ends;
            prepare(*own, *order);
            car->funcs.push_back(own);
        };
        for (const Ref<Pack>& car : level.packs) give(car);
        // Player batches live outside level.packs. A computer taking the
        // wheel needs the same gate or flag goal as the original grid.
        if (level.world.setup.rules.overdrive())
            for (const auto& seat : level.world.players) give(seat.car);
        return;
    }
}

}  // namespace rerun::world
