#pragma once
// Differences in automatic jh_SmartSignal starts between the arena
// packs and HD Europe. Indices refer to the source pack's function list.
// VERSIONS.md lists the checks on each side.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace rerun {

struct SignalChange {
    std::string_view pack;
    size_t functions;
    size_t index;
    int32_t signal;
};

inline constexpr std::array kXboxOnlyStarts{
    SignalChange{"cfGenericWinnerCircleANIM0", 369, 368, 1},
    SignalChange{"cfTR3GenericWinnerCircleANIM", 369, 368, 1},
    SignalChange{"cfTR2water", 1, 0, 0},
    SignalChange{"dwWeaponFactorySP", 4, 1, 0},
    SignalChange{"cfSP1JumpRamp0", 2, 0, 0},
    SignalChange{"jhSP1WCPRamp2", 1, 0, 0},
    SignalChange{"cfSP2RampA", 1, 0, 0},
    SignalChange{"cfSP2RampB", 1, 0, 0},
    SignalChange{"cfSP2RampC", 1, 0, 0},
    SignalChange{"cfSP2RampD", 1, 0, 0},
    SignalChange{"dwSP2UFO0", 13, 10, 3},
    SignalChange{"jhSP2RunningTarget", 485, 483, 0},
    SignalChange{"cfSP3SpeedRampTop", 10, 8, 3},
    SignalChange{"dwSP3SpeedRampBase1", 1, 0, 0},
    SignalChange{"jhSP3FlightRamp", 2, 1, 0},
};

// PS2 omits the bending animation. On HD its signal starts immediately
// before the shared, command-driven signal for the falling weight.
inline constexpr std::array kMissingStartsBefore{SignalChange{"dwDS1100TonWeight", 8, 1, 2}};

}  // namespace rerun
