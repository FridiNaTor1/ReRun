#pragma once
// What the display says when something of an arena, or a weapon's own trap, has ended a car
#include <array>

#include "funcs/weapon.h"

namespace rerun::funcs {

class KillCommentary final : public Weapon {
public:
    using Weapon::Weapon;

    struct Shared final : Weapon::Shared {
        using Weapon::Shared::Shared;
        std::array<int, 4> lines{};           // +70: numbers of texts, 0: no more
        std::array<std::string, 4> messages;  // +60: nothing reads them
        void load(world::Fields&) override;
        int count() const;  // 0x5bf80
    };

    // 0x5c070: puts them into any order. The same for all copies of a pack, as in the original
    void setLines(const std::array<int, 4>& lines);
    int killLine() override;  // 0x5c120: one after the other; 0: nobody gave any, and the original shows "StrBAD"
    void state(world::StateHash&) const override;
};

// What the pack's own one says, if it has one: as its function 3 (loaded) sets it for the things of the arenas
inline void setKillLines(const world::Pack& pack, const std::array<int, 4>& lines) {
    if (auto* commentary = dynamic_cast<KillCommentary*>(pack.find("dwKillCommentary", false))) commentary->setLines(lines);
}

}  // namespace rerun::funcs
