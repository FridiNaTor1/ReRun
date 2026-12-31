#pragma once
// The port's own settings: of this machine and not of a player, in one file beside the profiles. All of it is for the eyes, the ears and the
// hands; nothing here ever reaches a match, except as what somebody's hands do.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "shell/bindings.h"
#include "shell/touch.h"

namespace rerun::shell {

enum class WindowKind : uint8_t { Window, Borderless, FullScreen };

struct DisplaySettings {
    WindowKind window = WindowKind::Borderless;
    int monitor = 0;
    int width = 0, height = 0;      // with the whole screen for itself; 0: the monitor's own
    int wide = 0, high = 0;         // the picture's shape, 16 and 9; 0: the window's. Another one has black bars
    int scale = 100;                // per cent of the window's pixels that a match is drawn with
    int samples = 4;                // of a pixel at edges
    bool vsync = true;
    int rate = 0;                   // pictures a second: 0 as the display, kNoLimit, or as many. 30 shows only what was calculated, as the original
    int scoreSize = 100;            // per cent of the original's
    int scoreWide = 0, scoreHigh = 0;  // the displays keep inside of this shape; 0: they go to the edges
    int view = 100;                 // per cent of the original's angle
    bool hdLighting = true;
    bool originalLetters = false;   // of the installed version, else our own
    bool television = true;         // films stand in an old television, and that in a room; else 4:3 alone
    static constexpr int kNoLimit = -1;

    bool operator==(const DisplaySettings&) const = default;
};

struct Machine {
    DisplaySettings display;
    bool soundBehind = false;  // sound goes on while another window has the keyboard
    ControlSettings controls;
    bool awardMessages = true;  // in a match, when an achievement is reached
    std::string language;       // `de`; empty: the system's
    TouchSettings touch;

    bool operator==(const Machine&) const = default;
};

struct ScreenSize {
    int width = 0, height = 0;
    bool operator==(const ScreenSize&) const = default;
};
// What this machine can show
struct Ability {
    int monitors = 1;
    bool windows = true;                         // not on a phone: the system gives the whole screen
    std::vector<std::vector<ScreenSize>> sizes;  // of each monitor, with the whole screen for the game
    int samples = 1;                             // of a pixel, at most
    std::string language = "en";                 // the system's, if there are texts in it
};

// What becomes of the wishes with the monitors that are there: one that is gone is the first, a size that the monitor has not is its own, and
// only a full screen has a size at all. The settings keep the wish: the monitor may come back
struct WindowPlan {
    WindowKind kind = WindowKind::Window;
    int monitor = 0;
    ScreenSize size;
    bool operator==(const WindowPlan&) const = default;
};
WindowPlan planOf(const DisplaySettings& display, const Ability& ability);

std::string write(const Machine& machine);
// What is missing, unknown or impossible keeps its usual value: a file of an older or a newer version is no trouble
Machine readMachine(std::string_view text);

// Where it is kept. Without a file nothing is read or written: tests and hidden runs do not depend on anybody's settings
class MachineFile {
public:
    explicit MachineFile(std::filesystem::path file = {}) : file_(std::move(file)) {}
    Machine load() const;
    void save(const Machine& machine) const;  // a new file first, then it takes the old one's place

private:
    std::filesystem::path file_;
};

}  // namespace rerun::shell
