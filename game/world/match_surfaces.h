#pragma once

#include <string_view>

#include "physics/body_data.h"

namespace rerun::world {

// Change the numeric settings of a freshly parsed disc table once.
void matchSurfaces(physics::Materials& materials, std::string_view source, bool overdrive);

}  // namespace rerun::world
