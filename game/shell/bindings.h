#pragma once
// Which key, mouse button or part of a pad does what in a match. The menus' keys are fixed, so that nobody is locked out.
#include <array>
#include <cstdint>
#include <optional>

#include "prompts/family.h"
#include "prompts/source.h"

namespace rerun::shell {

enum class Action : uint8_t { Ahead, Back, Left, Right, NoseUp, NoseDown, Weapon, OwnWeapon, Shout, Horn, Heads, Layout, Pause, View, StuntUp, StuntDown, StuntLeft, StuntRight, Boost };
constexpr size_t kActions = 19;
constexpr std::array<const char*, kActions> kActionNames{"ahead", "back", "left", "right", "nose-up", "nose-down", "weapon", "own-weapon", "shout", "horn", "heads", "layout", "pause", "view", "stunt_up", "stunt_down", "stunt_left", "stunt_right", "boost"};  // in the file

using input::Source;

// Nose and stunts may have the same source, as the right stick does: with stunts in the match it does the stunt, with the Xbox version's rules it tilts
// the car
bool mayShare(Action a, Action b);

constexpr size_t kPlaces = 2;  // for each action

struct Bindings {
    std::array<std::array<Source, kPlaces>, kActions> of{};

    const std::array<Source, kPlaces>& operator[](Action action) const { return of[static_cast<size_t>(action)]; }
    std::optional<Action> doing(Source source) const;  // the first that it does, of those that are shown
    // Puts it there. If it did something else, that gets what was there before, or nothing; the answer says what
    std::optional<Action> bind(Action action, size_t place, Source source);
    // An action that keeps its usual sources gives up those that another one has
    void giveWay(Action action);
    bool operator==(const Bindings&) const = default;
};
Bindings usualKeys();
// The later versions': the PS2 version's and the HD version's are the same, with room for stunts and boost. Shoulders: both dodges, together a flip.
// Horn, heads and view are where the HD version has them or, where it has none, ours
Bindings usualPad();
Bindings xboxPad();   // the original's (joy0_* and p0_* on its disc)

struct ControlSettings {
    Bindings keys = usualKeys(), pad = usualPad();
    int deadZone = 20;          // per cent of a stick's or a trigger's way; 20 is the original's
    bool keyboardAlone = false;  // the keyboard is a player of its own, and the first pad the second one's
    std::optional<input::Family> buttons;  // whose the pages show; none: of what was used last
    bool operator==(const ControlSettings&) const = default;
};

// A page wants to know what is pressed next. Whoever has the keys and pads answers; the menus hear nothing meanwhile
struct Asked {
    enum class Of : uint8_t { Nothing, Keys, Pad } of = Of::Nothing;
    std::optional<Source> got;
};

}  // namespace rerun::shell
