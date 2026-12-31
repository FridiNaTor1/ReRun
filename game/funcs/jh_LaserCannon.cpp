// Use the same weapon with its later fields.
#include "world/behaviours.h"

namespace rerun::world::funcs {
extern const FuncClass dp_weaponLaser;
extern const FuncClass jh_LaserCannon;
constinit const FuncClass jh_LaserCannon{
    "jh_LaserCannon",
    [](World& w) { return dp_weaponLaser.makeShared(w); },
    [](World& w) { return dp_weaponLaser.make(w); }};
}  // namespace rerun::world::funcs
