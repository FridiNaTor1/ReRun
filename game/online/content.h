#pragma once

#include "data/disc.h"
#include "io/text.h"
#include "world/state_hash.h"

namespace rerun::online {
inline void addContent(world::StateHash& hash, const LevelData& level) {
    hash.add(level.materials);
    for (const auto& archive : level.archives()) for (const auto& file : archive.files()) {
        const auto name = lowerText(file.name);
        if (!name.ends_with(".drp") && !name.ends_with(".drb") && !name.ends_with(".drl")) continue;
        hash.add(name);
        hash.add(file.size);
        for (auto byte : archive.data(file)) hash.byte(byte);
    }
    if (level.laterArena()) addContent(hash, *level.laterArena());
    if (&level.laterPictures() != &level) addContent(hash, level.laterPictures());
}

// Two levels with the same number play the same match
inline uint64_t contentOf(const LevelData& level) {
    world::StateHash hash;
    addContent(hash, level);
    return hash.value();
}

}  // namespace rerun::online
