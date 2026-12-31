#include "prompts/source.h"

#include <algorithm>
#include <charconv>

namespace rerun::input {

std::string wordOf(Source s) {
    const auto text = [](const char* name) { return std::string(name ? name : ""); };
    switch (s.kind) {
        case Source::Kind::None: break;
        case Source::Kind::Key: {
            std::string name = text(SDL_GetScancodeName(static_cast<SDL_Scancode>(s.code)));
            // Keys without a name, those that share another one's, and those whose name is a sign that the file uses itself
            const bool own = SDL_GetScancodeFromName(name.c_str()) == s.code;
            std::replace(name.begin(), name.end(), ' ', '_');
            return !own || name == "-" || name[0] == '#' ? "#" + std::to_string(s.code) : name;
        }
        case Source::Kind::Mouse: return "mouse" + std::to_string(s.code);
        case Source::Kind::Button: return text(SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(s.code)));
        case Source::Kind::More: return text(SDL_GameControllerGetStringForAxis(static_cast<SDL_GameControllerAxis>(s.code))) + "+";
        case Source::Kind::Less: return text(SDL_GameControllerGetStringForAxis(static_cast<SDL_GameControllerAxis>(s.code))) + "-";
    }
    return "-";
}

Source sourceOf(std::string_view word, bool ofPad) {
    if (word.empty() || word == "-") return {};
    std::string name(word);
    if (ofPad) {
        if (word.back() == '+' || word.back() == '-') {
            const SDL_GameControllerAxis axis = SDL_GameControllerGetAxisFromString(name.substr(0, name.size() - 1).c_str());
            return axis == SDL_CONTROLLER_AXIS_INVALID ? Source{} : word.back() == '+' ? Source::more(axis) : Source::less(axis);
        }
        const SDL_GameControllerButton button = SDL_GameControllerGetButtonFromString(name.c_str());
        return button == SDL_CONTROLLER_BUTTON_INVALID ? Source{} : Source::button(button);
    }
    const auto number = [](std::string_view digits, int most) {
        int value = 0;
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        return error == std::errc() && end == digits.data() + digits.size() && value > 0 && value <= most ? value : 0;
    };
    if (word.size() > 1 && word[0] == '#') {
        const int code = number(word.substr(1), SDL_NUM_SCANCODES - 1);
        return code ? Source::key(static_cast<SDL_Scancode>(code)) : Source{};
    }
    if (word.starts_with("mouse")) {
        const int code = number(word.substr(5), 5);
        return code ? Source::mouse(code) : Source{};
    }
    std::replace(name.begin(), name.end(), '_', ' ');
    const SDL_Scancode key = SDL_GetScancodeFromName(name.c_str());
    return key == SDL_SCANCODE_UNKNOWN ? Source{} : Source::key(key);
}

}  // namespace rerun::input
