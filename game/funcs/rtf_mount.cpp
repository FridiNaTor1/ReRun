// It does nothing by itself; others look for it.
#include "funcs/mount.h"

#include <algorithm>

#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

// +34 is 2 on many and nothing reads it. +37 is never set
void Mount::Shared::load(world::Fields& f) {
    f.byte(0x34);
    place = f.byte(0x35);
    hold = f.byte(0x36);
}

void Mount::hang(world::Pack& what) { what.attachLater(*frame, shared->place); }

Mount* findMount(world::Pack& on, const world::Pack& what) {
    const world::SharedPack& wanted = *what.shared;
    if (wanted.hold == 0) on.throwOff(true, false);
    std::vector<world::Pack*> packs;
    on.allPacks(packs);
    Mount* found = nullptr;
    auto best = wanted.places.end();
    for (const world::Pack* pack : packs) {
        for (const world::Ref<world::Func>& func : pack->funcs) {
            auto* mount = dynamic_cast<Mount*>(func.get());
            if (!mount || mount->data().hold != wanted.hold) continue;
            // Of equal ones the first stays
            const auto at = std::find(wanted.places.begin(), wanted.places.end(), mount->data().place);
            if (at < best) best = at, found = mount;
        }
    }
    return found;
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_mount, rerun::funcs::Mount::Shared, rerun::funcs::Mount);
}
