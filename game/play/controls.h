#pragma once
// Pads, keys and the mouse as a player's input, by the bindings of the machine's settings. The usual ones of the pad are the original's (its settings
// on the disc, joy0_* and p0_*).
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "match/input.h"
#include "platform/input.h"
#include "shell/bindings.h"
#include "shell/hands.h"

namespace rerun::play {

// 0x1f1f40, 0x1f1fb0: sticks and triggers alike; the original's `deadZone` is 20 per cent
float outsideDeadZone(float value, int deadZone);
// The buttons that were held a moment ago, for a match by Overdrive's rules: there a source that does a stunt does not tilt the car. Without: the Xbox's rules
using StuntsBefore = std::optional<uint16_t>;
match::PlayerInput fromPad(const input::Pad& pad, const shell::Bindings& bindings, int deadZone, StuntsBefore before = std::nullopt);
match::PlayerInput fromKeys(const shell::Bindings& bindings, StuntsBefore before = std::nullopt);
match::PlayerInput both(const match::PlayerInput& a, const match::PlayerInput& b);

// Who sits at this machine: the first has the keyboard and the first pad, everybody else a pad; or the first has the keyboard alone and everybody
// else a pad. What is pressed and let go between two steps still counts in the next one.
class Controls {
public:
    // `settings` stays with the caller and may change at any time
    Controls(size_t seats, const shell::ControlSettings& settings) : settings_(&settings), pressed_(seats), held_(seats) {}
    void look();                             // after every event
    std::vector<match::PlayerInput> take();  // right before a step
    void drop();                             // nothing is pressed
    bool overdrive = false;                  // the running match's rules

private:
    match::PlayerInput now(size_t seat) const;
    const shell::ControlSettings* settings_;
    std::vector<uint16_t> pressed_, held_;  // since the last step; at the last look
};

// The pad of a seat, as a place in input::pads(); null: it has none, or it is not plugged in
std::optional<size_t> padOf(size_t seat, const shell::ControlSettings& settings);

// The same seats in the menus: cross, either stick, A or start, B or back; arrows, Enter or Space, Escape or Backspace; the
// left shoulder button or F for the friends. These are always the same.
// In a match the bindings say what is the pause, the layout and the heads. Start and Escape are the pause too, unless they do something else: so
// there is always a way out. What is held is added to what is in `hands` already
void addHands(std::span<shell::Hands> hands, const shell::ControlSettings& settings);

// Waits for the next key or button that a page asks for: one that was not down when the question came
class Catcher {
public:
    // After every event and once a picture. True while the menus are not to hear anything: also until what was pressed is let go
    bool look(shell::Asked& asked);

private:
    bool asks_ = false, waits_ = false;
    std::vector<shell::Source> down_;  // at the last look
    shell::Source answer_;
};

}  // namespace rerun::play
