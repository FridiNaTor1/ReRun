#pragma once
#include <cstdint>

namespace rerun::match {

// The seat keeps its number even after its car goes. Changes apply before
// the inputs of step at, counted from zero.
struct DriverChange {
    enum Driver : uint8_t { Computer, Gone, Player };
    uint32_t at;
    uint8_t player;
    Driver driver;

    bool operator==(const DriverChange&) const = default;
};

}  // namespace rerun::match
