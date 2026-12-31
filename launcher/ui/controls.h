#pragma once
// What the player wants, from any pad, the keyboard or the mouse; and the pictures of the buttons of whatever was used last.
#include <bitset>
#include <map>
#include <string>

#include "paint.h"
#include "platform/input.h"
#include "prompts/prompts.h"

namespace rerun::ui {

struct Intent {
    int x = 0, y = 0;         // a step to the side or up and down; repeats while held
    bool accept = false, back = false, more = false;  // `more`: X, Square or the Tab key
    int page = 0;             // the shoulders, Page Up and Page Down
    float scroll = 0;         // lines, down is more: the wheel and the right stick
    bool pointerMoved = false, click = false, pointerHeld = false, any = false;
    Vec pointer{-1000, -1000};  // in units of the page
};

class Controls {
public:
    void event(const SDL_Event& event);  // each one, before read
    // After the frame's events. `unit`: pixels of the target in a unit of the page; `pixels`: of the target in one of the window's points
    Intent read(SDL_Window* window, float unit, float pixels, float dt);
    // What is held now does nothing until it has been let go: after coming back from the game
    bool touching = false;
    void forget() { waits_ = true; }

    enum class Button : uint8_t { Accept, Back, More, Move, Change, Pages };
    input::Source source(Button button) const;
    input::Family family() const;
    void picture(Paint& paint, Button button, Vec middle, float size);
    void show(input::Family family) { shown_ = family, shows_ = true; }  // whatever is plugged in: for pictures of the pages

private:
    std::map<std::string, Picture> sheets_;
    std::bitset<SDL_CONTROLLER_BUTTON_MAX> tapped_;
    bool clicked_ = false;
    int heldX_ = 0, heldY_ = 0, heldPage_ = 0;
    float waitX_ = 0, waitY_ = 0, waitPage_ = 0;
    bool acceptHeld_ = false, backHeld_ = false, moreHeld_ = false, clickHeld_ = false, waits_ = true, shows_ = false;
    Vec pointer_{-1000, -1000};
    input::Family shown_ = input::Family::Xbox;
};

}  // namespace rerun::ui
