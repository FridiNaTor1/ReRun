#pragma once
#include <optional>

#include "physics/cut.h"
#include "world/pack.h"
#include "world/random.h"

namespace rerun::funcs {

// HD 0x13c2b8. The weight left on the car, rounded down.
constexpr int panelWeight(int whole, float life) { return static_cast<int>(whole * (0.375 + 0.625 * life * life)); }

struct PanelLaunch {
    physics::Motion speed;
    double seconds;
};
PanelLaunch launchPanel(const world::Frame& car, const physics::V3& at, world::Random& random);

// One of the small panels that are still on the car and may come off, or none (HD 0x13e2f8)
struct LoosePanel {
    const pita::Pack* mesh;
    physics::Pose place;
};
std::optional<LoosePanel> anyPanel(const world::Pack& car, world::Random& random);

void panels(world::Pack& car, const physics::V3& hit);
int panelWeight(const world::Pack& car);
std::vector<physics::CutPart> panelsForCut(const world::Pack& car);

}  // namespace rerun::funcs
