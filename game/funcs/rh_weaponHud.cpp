// The weapon in a player's hand on the screen. It changes nothing; view/display draws it.
#include <algorithm>

#include "funcs/player.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> unknown, frame;   // +34, +48
    physics::V3 position;         // +3c
    void load(Fields& f) override {
        f("l1_defaultWeapon", unknown);
        f("l1_weaponPosition", position);
        f("weaponFrame", frame);
    }
};

struct WeaponHud : Func {
    using Func::Func;

    // The choice of 0x76d00: the one with the least left, the first of equal ones; one that does not run out only without another
    void show(Picture& picture) const override {
        for (const Player& player : world.players) {
            SeenWeapon& seen = picture.weapons.emplace_back();
            float most = 0;
            for (const Ref<Pack>& held : player.car->children)
                for (const Ref<Func>& func : held->funcs) {
                    if (func->sought != Sought::Weapon || !func->shared->data) continue;
                    const auto* weapon = static_cast<const rerun::funcs::Weapon*>(func.get());
                    const auto& data = held->shared->data;
                    if (weapon->slot < 3 || weapon->slot > 4) continue;  // what was found
                    const float left = weapon->part();
                    const float weight = left < 0 ? 1.0f : 3.0f - std::min(left, 1.0f);
                    if (weight > most) {
                        most = weight;
                        seen.pack = &data, seen.weapon = func->shared->data, seen.left = left;
                    }
                }
            // Touch shows the two actual triggers (0x1bdc80), including a car's built-in
            // weapon and nested attachments. The ammo display above keeps its own choice.
            if (const auto* driver = dynamic_cast<const rerun::funcs::PlayerFunc*>(player.car->find("rtf_player", false))) {
                for (const auto& weapon : driver->weapons) {
                    if (!weapon) continue;
                    const auto* icon = dynamic_cast<const Resource*>(weapon->common().picture.get());
                    if (!icon) continue;
                    if (weapon->slot == 2) seen.personal = &icon->data;
                    if (weapon->slot == 3) seen.pickup = &icon->data;
                }
            }
        }
    }
};

}  // namespace

RERUN_FUNC(rh_weaponHud, Shared, WeaponHud);

}  // namespace rerun::world
