#include "shell/devices.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "platform/input.h"
#include "play/controls.h"

namespace rerun::shell {

using input::Family;

void lookAtDevices(State& state) {
    const ControlSettings& settings = state.machine.controls;
    const std::vector<input::Pad>& pads = input::pads();
    const int last = input::lastUsed();
    // A player's own choice, then that of the machine
    const auto wanted = [&](size_t seat, Family held) {
        const auto& own = state.profiles[seat].buttons;
        return own ? *own : settings.buttons ? *settings.buttons : held;
    };
    const Family device = last == input::kKeyboard ? Family::Keyboard : pads[static_cast<size_t>(last)].family;
    for (size_t i = 0; i < kSeats; i++) {
        const std::optional<size_t> pad = play::padOf(i, settings);
        const bool keys = i == 0 && (!pad || input::keysAfter(*pad));  // the first has both, or only the keys
        state.shownTo[i] = wanted(i, keys ? Family::Keyboard : pad ? pads[*pad].family : device);
    }
    const size_t seat = last == input::kKeyboard ? 0 : static_cast<size_t>(last) + settings.keyboardAlone;
    state.shown = seat < kSeats ? wanted(seat, device) : device;
    // The page about pads, also for those who have come to it with the keyboard
    state.padShown = Family::Xbox;
    const auto isPad = [](Family f) { return f != Family::Keyboard; };
    if (isPad(state.shown)) state.padShown = state.shown;
    else
        for (size_t i = 0; i < pads.size(); i++)
            if (pads[i].id >= 0) {
                const size_t of = i + settings.keyboardAlone;
                const Family family = of < kSeats ? wanted(of, pads[i].family) : pads[i].family;
                state.padShown = isPad(family) ? family : pads[i].family;
                break;
            }
}

MenuButtons buttonsOf(const State& state, double now, int who, bool together) {
    if (who >= 2 && static_cast<size_t>(who) < kSeats + 2) return {state.shownTo[static_cast<size_t>(who) - 2]};
    std::vector<Family> all;
    for (size_t i = 0; together && i < kSeats; i++)
        if (state.characters[i] && std::find(all.begin(), all.end(), state.shownTo[i]) == all.end()) all.push_back(state.shownTo[i]);
    if (all.empty()) return {state.shown};
    if (all.size() == 1) return {all.front()};
    // Like a card that is turned over
    constexpr double kStays = 1.6, kTurns = 0.12;  // seconds; the second one of each half
    const double beat = now / kStays, in = (beat - std::floor(beat)) * kStays;
    const size_t at = static_cast<size_t>(static_cast<long long>(std::floor(beat))) % all.size();
    return {all[at], static_cast<float>(std::clamp(std::min(in, kStays - in) / kTurns, 0.0, 1.0))};
}

}  // namespace rerun::shell
