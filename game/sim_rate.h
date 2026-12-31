#pragma once

#include <cstdint>

namespace rerun {

// piSimStepsPerSecond (0x2b0ad0): the world always moves in steps of this length, whatever the display shows
constexpr int kStepsPerSecond = 30;

// The clock starts at step 8192 * 30. Round the product, not the step number.
constexpr float timeAtStep(uint32_t step, float length = 1.f / kStepsPerSecond) {
    return static_cast<float>(static_cast<double>(step) * length);
}

}  // namespace rerun
