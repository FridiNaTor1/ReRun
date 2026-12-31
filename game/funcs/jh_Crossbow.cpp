// Use the same weapon with its later fields.
#include "world/behaviours.h"

namespace rerun::world::funcs {
extern const FuncClass jh_ProjectileLauncher;
extern const FuncClass jh_Crossbow;
constinit const FuncClass jh_Crossbow{
    "jh_Crossbow",
    [](World& w) { return jh_ProjectileLauncher.makeShared(w); },
    [](World& w) { return jh_ProjectileLauncher.make(w); }};
}  // namespace rerun::world::funcs
