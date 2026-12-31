#include "funcs/whose.h"

namespace rerun::funcs {

world::Pack* whoseIs(const world::Pack& pack) {
    world::Pack* root = const_cast<world::Pack&>(pack).rootPack();
    if (root->kind() == 6) return root;
    for (const char* name : {"dwDamager", "jh_Bullet", "jh_Explosion", "jh_Exploder", "dp_weaponLaserBolt"})
        if (const world::Func* func = root->find(name, false)) {
            const auto* owned = dynamic_cast<const Owned*>(func);
            return owned ? owned->whose() : nullptr;
        }
    return nullptr;
}

}  // namespace rerun::funcs
