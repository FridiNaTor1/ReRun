#include "funcs/car.h"
#include "funcs/match_parts.h"

namespace rerun::world {

WinController* findWinController(const World& world) {
    for (const Ref<Pack>& pack : world.activeScreens)
        if (Func* found = pack->find("rh_winController", false)) return dynamic_cast<WinController*>(found);
    return nullptr;
}

void setBalance(Pack& car, float factor) {
    if (!car.active || car.player) return;
    if (auto* own = dynamic_cast<funcs::Car*>(car.find("rtf_car", false))) own->car.power = factor;
}

}  // namespace rerun::world
