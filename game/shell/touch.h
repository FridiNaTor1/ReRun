#pragma once
// Coordinates in the drawable area, independent of resolution. One captured control per finger.
#include <array>
#include <cstdint>
#include <optional>

#include "view/flat.h"
#include "platform/input.h"
#include "shell/bindings.h"
#include "shell/hands.h"

namespace rerun::shell {

struct TouchSettings {
    int size = 100, inset = 0, lift = 0;  // percentages of the usual size, screen width and screen height
    int opacity = 45;
    bool leftHanded = false;
    bool operator==(const TouchSettings&) const = default;
};

class Touch {
public:
    enum class Use { Local, Online, Watching };
    void layout(float width, float height, TouchSettings settings, Use use = Use::Local);
    std::optional<Action> down(int64_t id, float x, float y);
    void move(int64_t id, float x, float y);
    void up(int64_t id);
    void clear();
    void menu(const SDL_TouchFingerEvent& finger, float x, float y, Hands& hands);
    bool held(Action action) const;
    input::Pad pad(const Bindings& defaults, bool overdrive = false) const;
    void draw(view::Flat& flat, const view::Picture* fire, const view::Picture* personal) const;
    // Every control that is there: its middle and half sizes in the drawable area
    template <class Each>
    void controls(Each&& each) const {
        for (const Key& key : keys_)
            if (shown && available(key.action)) each(key.action, key.x, key.y, key.w, key.h);
    }
    float width() const { return width_; }
    // Clear space between the two hands and below Pause, in pixels.
    view::Box freeArea() const;
    bool shown = false;

private:
    Use use_ = Use::Local;
    bool available(Action action) const;
    struct Key {
        Action action;
        float x, y, w, h;  // centre and half sizes
        std::optional<int64_t> finger;
        bool contains(float px, float py) const;
    };
    std::optional<int64_t> gesture_;
    float startX_ = 0, startY_ = 0;
    int opacity_ = 45;
    float width_ = 0, height_ = 0;
    float horizontal_ = 0, vertical_ = 0;
    std::array<Key, 12> keys_{};
};

}  // namespace rerun::shell
