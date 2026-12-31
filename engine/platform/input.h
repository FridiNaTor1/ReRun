#pragma once
// Keyboard, mouse and any number of SDL gamepads. Events go in once a frame, the rest of the program asks for states.
#include <SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/real_pads.h"
#include "prompts/family.h"

namespace rerun::input {

struct Pad {
    SDL_JoystickID id = -1;
    std::array<float, SDL_CONTROLLER_AXIS_MAX> axis{};  // -1 to 1, triggers 0 to 1, no dead zone yet
    std::array<bool, SDL_CONTROLLER_BUTTON_MAX> button{};
    Family family = Family::Xbox;  // whose buttons it has; Steam may tell so later, or put another pad in its place
};

bool open();  // after the window; false without gamepad support (keyboard and mouse still work)
void close();
void beginFrame();  // before the frame's events
// True for a press or axis movement that selects a prompt device. A key
// consumed by a text field selects the keyboard without triggering a binding.
bool handleEvent(const SDL_Event& event, bool consumed = false);

// Only requested by an explicit paste action in a password field.
std::string clipboardText();
bool held(SDL_Scancode key);
bool pressed(SDL_Scancode key);  // since beginFrame
struct Mouse {
    float x = 0, y = 0;    // moved since beginFrame, in pixels
    float wheel = 0;
    std::array<bool, 6> button{};  // by SDL's numbers: 1 left, 2 the wheel, 3 right, 4 and 5 at the side
};
const Mouse& mouse();
const std::vector<Pad>& pads();  // stable slots, one for each real controller; id -1 and neutral input until a replacement plugs in
// What somebody has used last: a place in pads(), kKeyboard for keys and mouse. Before that the first pad, if there is one
constexpr int kKeyboard = -1;
int lastUsed();
bool keysAfter(size_t pad);  // the keyboard or the mouse has been used after this pad, or that never
void lookForPads(PadPlaces places);  // for tests: folders of their own in place of the system's
// The two motors, 0 to 0xffff: until `milliseconds` are over or the next call. A pad without motors does nothing
void shake(size_t pad, uint16_t strong, uint16_t weak, uint32_t milliseconds);

}  // namespace rerun::input
