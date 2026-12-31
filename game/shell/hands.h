#pragma once
namespace rerun::shell {

// What somebody at this machine holds in the menus: all devices of one seat together
struct Hands {
    bool there = false;
    bool up = false, down = false, left = false, right = false;
    bool accept = false, back = false;
    bool key = false, done = false;  // on a keyboard of the menus: the chosen key, and what is written is ready. A and START alone, which are both an `accept` elsewhere
    bool again = false;  // once more, at a match's end: the original's X
    bool start = false, help = false, radar = false, view = false;  // in a match: the pause, the pads' layout, the heads at the edges, the next view
    bool friends = false;  // in the menus: who is there to play with
    bool older = false, newer = false;  // in the chat: the lines before and after
    bool tap = false;
    bool corner = false;  // the tap was where most pages have their Back: `back` is true, `tap` is not
    float x = 0, y = 0;  // tap in page coordinates
    float swipe = 0;     // how far a finger went down before it let go: also a `down`, or an `up` below zero
};

}  // namespace rerun::shell
