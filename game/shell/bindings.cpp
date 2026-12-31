#include "shell/bindings.h"

#include <algorithm>

namespace rerun::shell {

bool mayShare(Action a, Action b) {
    const auto tilts = [](Action x) { return x == Action::NoseUp || x == Action::NoseDown; };
    const auto stunt = [](Action x) { return x >= Action::StuntUp && x <= Action::StuntRight; };
    return (tilts(a) && stunt(b)) || (stunt(a) && tilts(b));
}

void Bindings::giveWay(Action action) {
    for (Source& mine : of[static_cast<size_t>(action)])
        for (size_t a = 0; a < kActions; a++) {
            const auto other = static_cast<Action>(a);
            if (other != action && !mayShare(action, other) && std::find(of[a].begin(), of[a].end(), mine) != of[a].end()) mine = {};
        }
}

std::optional<Action> Bindings::doing(Source source) const {
    for (size_t a = 0; a < kActions; a++)
        if (source && std::find(of[a].begin(), of[a].end(), source) != of[a].end()) return static_cast<Action>(a);
    return std::nullopt;
}

std::optional<Action> Bindings::bind(Action action, size_t place, Source source) {
    Source& here = of[static_cast<size_t>(action)][place];
    if (here == source) return std::nullopt;
    std::optional<Action> from;
    for (size_t a = 0; a < kActions; a++)
        for (Source& other : of[a]) {
            if (other != source || !source || mayShare(action, static_cast<Action>(a))) continue;
            other = here;
            if (static_cast<Action>(a) != action) from = static_cast<Action>(a);
        }
    here = source;
    return from;
}

Bindings usualKeys() {
    const auto key = [](SDL_Scancode k) { return Source::key(k); };
    Bindings out;
    out.of = {{{key(SDL_SCANCODE_W)}, {key(SDL_SCANCODE_S)}, {key(SDL_SCANCODE_A), key(SDL_SCANCODE_LEFT)}, {key(SDL_SCANCODE_D), key(SDL_SCANCODE_RIGHT)}, {key(SDL_SCANCODE_DOWN)},
               {key(SDL_SCANCODE_UP)}, {key(SDL_SCANCODE_SPACE)}, {key(SDL_SCANCODE_LCTRL)}, {key(SDL_SCANCODE_T)}, {key(SDL_SCANCODE_F)}, {key(SDL_SCANCODE_R)}, {key(SDL_SCANCODE_F1)},
               {key(SDL_SCANCODE_ESCAPE)}, {key(SDL_SCANCODE_C)}, {key(SDL_SCANCODE_I)}, {key(SDL_SCANCODE_K)}, {key(SDL_SCANCODE_J)}, {key(SDL_SCANCODE_L)}, {key(SDL_SCANCODE_LSHIFT)}}};
    return out;
}

Bindings xboxPad() {
    const auto button = [](SDL_GameControllerButton b) { return Source::button(b); };
    Bindings out;
    out.of = {{{Source::more(SDL_CONTROLLER_AXIS_TRIGGERRIGHT), button(SDL_CONTROLLER_BUTTON_DPAD_UP)},
               {Source::more(SDL_CONTROLLER_AXIS_TRIGGERLEFT), button(SDL_CONTROLLER_BUTTON_DPAD_DOWN)},
               {Source::less(SDL_CONTROLLER_AXIS_LEFTX), button(SDL_CONTROLLER_BUTTON_DPAD_LEFT)},
               {Source::more(SDL_CONTROLLER_AXIS_LEFTX), button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)},
               {Source::more(SDL_CONTROLLER_AXIS_LEFTY), Source::more(SDL_CONTROLLER_AXIS_RIGHTY)},
               {Source::less(SDL_CONTROLLER_AXIS_LEFTY), Source::less(SDL_CONTROLLER_AXIS_RIGHTY)},
               {button(SDL_CONTROLLER_BUTTON_A), button(SDL_CONTROLLER_BUTTON_RIGHTSTICK)},
               {button(SDL_CONTROLLER_BUTTON_B)},
               {button(SDL_CONTROLLER_BUTTON_Y)},
               {button(SDL_CONTROLLER_BUTTON_X)},
               {button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)},  // the console's black one
               {button(SDL_CONTROLLER_BUTTON_BACK)},
               {button(SDL_CONTROLLER_BUTTON_START)},
               {},  // the view; from here on ours: the Xbox version has nothing of it, so only what is free
               {Source::less(SDL_CONTROLLER_AXIS_RIGHTY)},
               {Source::more(SDL_CONTROLLER_AXIS_RIGHTY)},
               {Source::less(SDL_CONTROLLER_AXIS_RIGHTX)},
               {Source::more(SDL_CONTROLLER_AXIS_RIGHTX)},
               {button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)}}};
    return out;
}

Bindings usualPad() {
    const auto button = [](SDL_GameControllerButton b) { return Source::button(b); };
    Bindings out = xboxPad();  // the sticks, the triggers and the cross are the same
    const auto put = [&](Action action, Source first, Source second = {}) { out.of[static_cast<size_t>(action)] = {first, second}; };
    put(Action::Weapon, button(SDL_CONTROLLER_BUTTON_A));
    put(Action::Horn, button(SDL_CONTROLLER_BUTTON_LEFTSTICK));
    put(Action::Heads, button(SDL_CONTROLLER_BUTTON_RIGHTSTICK));
    put(Action::Layout, {});
    put(Action::View, button(SDL_CONTROLLER_BUTTON_BACK));
    put(Action::StuntLeft, out[Action::StuntLeft][0], button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER));
    put(Action::StuntRight, out[Action::StuntRight][0], button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER));
    put(Action::Boost, button(SDL_CONTROLLER_BUTTON_X));
    return out;
}

}  // namespace rerun::shell
