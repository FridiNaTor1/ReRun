// Use the same weapon with its later fields.
#include "world/behaviours.h"

namespace rerun::world::funcs {
extern const FuncClass dp_weaponNewSpring;
extern const FuncClass jh_Spring;
constinit const FuncClass jh_Spring{
    "jh_Spring",
    [](World& w) { return dp_weaponNewSpring.makeShared(w); },
    [](World& w) { return dp_weaponNewSpring.make(w); }};
}  // namespace rerun::world::funcs
