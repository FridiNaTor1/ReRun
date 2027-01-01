#pragma once
// The game as its player sees it: the menus in a window, or hidden with recorded presses.
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "data/disc.h"
#include "play/measure.h"
#include "shell/machine.h"

namespace rerun::online { class Service; }

namespace rerun::shell {

struct Directory;

struct RunOptions {
    std::filesystem::path saves;  // the profiles
    Machine machine;                    // as it is at the start
    std::filesystem::path machineFile;  // where changes of it go; empty: nowhere
    std::filesystem::path matches;      // the last matches' recordings; empty: none are kept
    std::string version;                // of the program, for these
    std::filesystem::path data, later;  // where `disc` is from: the other installed versions are beside it, for a replay
    int page = 0;                 // the menus begin with this one (PageId)
    std::string film;             // played at once, over that page
    bool unlockAll = false;       // all weapons, arenas, characters, looks and films are open in the menus of this run; nothing of it is saved
    bool touch = false;  // Play was tapped in the launcher
    std::string language = "en";  // system language, English in a hidden run
    bool hidden = false;
    int width = 1280, height = 720;  // hidden: of the pictures
    int rate = 0;                    // hidden: pictures a second; 0: 30
    // Hidden: PICTURE:KEY,... with up down left right a b x start help radar view friends, a 2 to 4 before it for the other players; + before
    // that holds the key down until the same with a -. `shot` keeps this picture too, as FILE-1, FILE-2 ... beside the
    // screenshot, `load` one of the arena's loading, `award:ID` shows every player that achievement's message
    // In a window: STEP:KEY,... with the keyboard's names for keys (Escape, Return, W), + and - as above, and `away`, `back`
    // (another window has the keyboard, and not any more) and `quit`. While a match plays each comes when a step is on its way
    std::string press;
    std::filesystem::path screenshot;
    std::filesystem::path keep;   // the last match's recording goes here when it ends; empty: nowhere
    std::filesystem::path sound;  // hidden: all that is heard, as a .wav; empty: nothing is mixed. Only a window opens the sound device
    std::vector<input::Family> hold;  // hidden: what the players seem to hold, in the order of the seats; an Xbox's pad after the last
    int screenshotAt = 1;  // the picture that is kept, counted from 1; the program ends after it
    // Where the match's steps are worked out. Hidden: with Steps::Aside each is taken when the next is due
    play::Steps steps = play::Steps::Choose;
    online::Service* service = nullptr;  // connected private game, owned by the caller
    Directory* directory = nullptr;     // signed-in browser, optional
    std::function<void(uint64_t)> poll;  // transport on this thread, monotonic milliseconds
    play::Measure measure;  // hidden, if it has pictures: they come after that one, and are timed
};

// The display is there already. What it returns is what the program ends with
int run(const Disc& disc, const RunOptions& options);

}  // namespace rerun::shell
