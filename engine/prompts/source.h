#pragma once
// A key, a mouse button or a part of a pad
#include <SDL.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace rerun::input {

struct Source {
    enum class Kind : uint8_t { None, Key, Mouse, Button, More, Less };  // More and Less: the two halves of an axis; SDL's sticks are positive to the right and down
    Kind kind = Kind::None;
    int16_t code = 0;  // SDL's scancode, mouse button, pad button or axis
    explicit operator bool() const { return kind != Kind::None; }
    bool ofPad() const { return kind >= Kind::Button; }
    bool operator==(const Source&) const = default;

    static Source key(SDL_Scancode k) { return {Kind::Key, static_cast<int16_t>(k)}; }
    static Source mouse(int button) { return {Kind::Mouse, static_cast<int16_t>(button)}; }
    static Source button(SDL_GameControllerButton b) { return {Kind::Button, static_cast<int16_t>(b)}; }
    static Source more(SDL_GameControllerAxis a) { return {Kind::More, static_cast<int16_t>(a)}; }
    static Source less(SDL_GameControllerAxis a) { return {Kind::Less, static_cast<int16_t>(a)}; }
};

// The whole cross of a pad, for pictures only
inline const Source kCross = Source::button(SDL_CONTROLLER_BUTTON_MAX);

// A word for the file: Left_Ctrl, mouse1, rightshoulder, leftx-; "-" for nothing
std::string wordOf(Source source);
Source sourceOf(std::string_view word, bool ofPad);  // nothing if there is no such thing: A is a key and a button

}  // namespace rerun::input
