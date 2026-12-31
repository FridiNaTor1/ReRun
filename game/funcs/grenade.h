#pragma once
#include <string_view>

namespace rerun::world {
class Pack;
}

namespace rerun::funcs {

// The two launchers load different batches. Number grenades on release.
inline constexpr std::string_view kGrenadeEvent = "grenade";
float grenadeFuse(const world::Pack& pack);
void restoreGrenadeFuse(world::Pack& pack, float seconds);

}  // namespace rerun::funcs
