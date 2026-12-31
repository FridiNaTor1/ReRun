#pragma once
// One press is one press, whatever it opens and whoever else has the same button down.
#include <array>
#include <cstdint>
#include <vector>

#include "shell/hands.h"
#include "shell/page.h"

namespace rerun::shell {

// What the menus show: with any other number in it a new page has opened, or a question over the old one
struct Shown {
    std::vector<int> what;
    bool apart = false;  // everybody has something of his own there
    bool operator==(const Shown& other) const { return what == other.what; }
};

// Between the devices and the pages, once a step.
// - What is held while a page opens is nothing to it until it is let go.
// - The same button on another pad is part of the press that began before it, as long as that one is held. Where everybody has something of his own this
//   goes only for a press that has opened the page. A button that has been down for half a second is not somebody's press any more and keeps nobody waiting.
// Nothing here waits: a press counts in the step in which it comes
class Presses {
public:
    std::array<Hands, kSeats> take(const std::array<Hands, kSeats>& hands, Shown shown);

private:
    static constexpr int kPress = 15;  // steps
    struct Key {
        std::array<int, kSeats> held{};   // steps since it went down
        std::array<bool, kSeats> spent{};  // until it is let go
        bool opened = false;               // the page, and somebody still has it down
    };
    std::array<Key, 12> keys_{};
    Shown shown_;
};

}  // namespace rerun::shell
