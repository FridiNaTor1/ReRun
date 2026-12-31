#pragma once
// One texture per weapon number on the later shelves. The Xbox sheets skip the five unused numbers.
#include "data/disc.h"
#include "pita/parts.h"

namespace rerun {

inline const pita::MeshPart* weaponSigns(const pita::Pack& pack) {
    if (!pita::function(pack, "rh_unlockedWeaponSpawn")) return nullptr;
    for (const auto* mesh : pack.meshes)
        for (const auto& part : mesh->parts)
            if (part.textures.size() > 2) return &part;
    return nullptr;
}

struct SignSheet {
    const pita::Pack* pack;
    const pita::MeshPart* part;
};

inline SignSheet laterSigns(const LevelData& data, const pita::Pack& shelf) {
    const auto* pack = shelf.layout != pita::Layout::Xbox ? &shelf
                     : &data.laterPictures() != &data ? data.laterPictures().pack(shelf.name) : nullptr;
    return {pack, pack ? weaponSigns(*pack) : nullptr};
}

}  // namespace rerun
