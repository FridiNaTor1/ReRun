#include "shell/touch.h"

#include <algorithm>
#include <cmath>

namespace rerun::shell {
namespace {
using A = Action;

// Touch sticks and triggers have the same resolution as SDL's controller axes.
float axis(float v) {
    return static_cast<float>(std::lround(32767 * std::clamp(v, -1.0f, 1.0f))) / 32767;
}

}  // namespace

bool Touch::available(Action action) const {
    if (use_ == Use::Watching) return action == A::Pause;  // return to the room
    return action != A::View || use_ == Use::Local;  // the network timeline supplies its own cameras
}

void Touch::layout(float width, float height, TouchSettings settings, Use use) {
    if (use != use_) clear();
    use_ = use;
    width_ = width, height_ = height, opacity_ = settings.opacity;
    // Our landscape phone (1440 by 648) and tablet (1120 by 840) layouts share the two bottom corners.
    const float unit = std::min(height / 648, width * 1.05f / 1120);
    // Reserve the top quarter for the score, weapon and pause, even at maximum lift.
    const float left = 40 * unit + width * settings.inset / 100;
    const float right = width - 34 * unit - width * settings.inset / 100;
    const float bottom = height - 40 * unit - height * settings.lift / 100;
    // 279 and 393 are the inner edges of the two clusters below. Keep at least
    // 20% of the width for radar even when a tablet has both insets at maximum.
    const float s = std::min({unit * settings.size / 100, (bottom - .25f * height) / 384,
                              (right - left - .2f * width) / (279+393)});
    const auto place = [&](size_t i, A action, float x, float y, float w, float h) {
        keys_[i] = {action, x < 0 ? right + x * s : left + x * s, bottom - y * s, w * s, h * s, keys_[i].finger};
    };
    place(0, A::Ahead, 144, 138, 135, 135);
    place(1, A::Horn, 75, 340, 60, 32);
    place(2, A::Shout, 216, 340, 60, 32);
    place(3, A::Weapon, -105, 102, 97, 97);
    place(4, A::OwnWeapon, -282, 78, 73, 73);
    place(5, A::Boost, -89, 304, 77, 77);
    place(6, A::StuntUp, -290, 350, 34, 34);
    place(7, A::StuntDown, -290, 212, 34, 34);
    place(8, A::StuntLeft, -359, 281, 34, 34);
    place(9, A::StuntRight, -221, 281, 34, 34);
    // Two taps beside the ammunition, inside the top quarter even at maximum size.
    const float top = std::min(s, unit);
    keys_[10] = {A::Pause, width - 34 * unit - 73 * top, 49 * unit, 60 * top, 32 * top, keys_[10].finger};
    keys_[11] = {A::View, keys_[10].x, 122 * unit, 60 * top, 32 * top, keys_[11].finger};
    if (settings.leftHanded) {
        for (Key& key : keys_)
            if (key.action != A::Pause && key.action != A::View) key.x = width - key.x;
        std::swap(keys_[8].x, keys_[9].x);  // left still points left
    }
}

bool Touch::Key::contains(float px, float py) const {
    const float dx = std::max(0.0f, std::abs(px - x) - (w - h));
    const float dy = py - y;
    return dx * dx + dy * dy <= h * h;
}

std::optional<Action> Touch::down(int64_t id, float x, float y) {
    shown = true;
    up(id);
    for (Key& key : keys_) {
        if (!available(key.action) || key.finger || !key.contains(x * width_, y * height_)) continue;
        key.finger = id;
        move(id, x, y);
        return key.action;
    }
    return std::nullopt;
}

void Touch::move(int64_t id, float x, float y) {
    const Key& stick = keys_.front();
    if (stick.finger != id) {
        // Hold through the small gaps. Never steal another finger's control or slide into Pause or View.
        for (Key& from : keys_) {
            if (from.finger != id || from.action == A::Pause || from.action == A::View) continue;
            for (Key& to : keys_) {
                if (to.finger || to.action == A::Ahead || to.action == A::Pause || to.action == A::View || !to.contains(x * width_, y * height_)) continue;
                from.finger.reset();
                to.finger = id;
                return;
            }
        }
        return;
    }
    horizontal_ = axis((x * width_ - stick.x) / (stick.w * 0.75f));
    vertical_ = axis((y * height_ - stick.y) / (stick.h * 0.75f));
}

void Touch::up(int64_t id) {
    if (keys_.front().finger == id) horizontal_ = vertical_ = 0;
    for (Key& key : keys_)
        if (key.finger == id) key.finger.reset();
}

void Touch::menu(const SDL_TouchFingerEvent& finger, float x, float y, Hands& hands) {
    const float scale = std::min(width_ / 640, height_ / 480);
    if (scale <= 0) return;
    x *= width_ / scale;
    y *= height_ / scale;
    if (finger.type == SDL_FINGERDOWN && !gesture_) {
        gesture_ = finger.fingerId;
        startX_ = x, startY_ = y;
    }
    if (finger.type != SDL_FINGERUP || gesture_ != finger.fingerId) return;
    gesture_.reset();
    const float dx = x - startX_, dy = y - startY_;
    if (std::max(std::abs(dx), std::abs(dy)) >= 24) {
        if (std::abs(dx) > std::abs(dy)) (dx > 0 ? hands.right : hands.left) = true;
        else (dy > 0 ? hands.down : hands.up) = true, hands.swipe += dy;
    } else {
        hands.corner = x >= 10 && x < 94 && y >= 10 && y < 48;
        (hands.corner ? hands.back : hands.tap) = true;
        hands.x = x + 320 - width_ / (2 * scale);
        hands.y = y + 240 - height_ / (2 * scale);
    }
}

void Touch::clear() {
    gesture_.reset();
    for (Key& key : keys_) key.finger.reset();
    horizontal_ = vertical_ = 0;
}

bool Touch::held(Action action) const {
    for (const Key& key : keys_)
        if (key.action == action && key.finger) return true;
    return false;
}

input::Pad Touch::pad(const Bindings& defaults, bool overdrive) const {
    input::Pad out;
    out.axis[SDL_CONTROLLER_AXIS_LEFTX] = horizontal_;
    out.axis[SDL_CONTROLLER_AXIS_LEFTY] = vertical_;  // pitch in the air
    out.axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = std::max(0.0f, -vertical_);
    out.axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = std::max(0.0f, vertical_);
    // Use named actions so a new default layout cannot swap horn and boost.
    // With Xbox rules a stunt must not move the stick that also controls pitch.
    for (const Key& key : keys_) {
        // View is a shell tap. Sending Back to the match as well would also request Skip.
        if (!key.finger || key.action == A::Ahead || key.action == A::View || (!overdrive && key.action >= A::StuntUp)) continue;
        const Source source = defaults[key.action].front();
        const auto at = static_cast<size_t>(source.code);
        if (source.kind == Source::Kind::Button && at < out.button.size()) out.button[at] = true;
        if (source.kind == Source::Kind::Less && at < out.axis.size()) out.axis[at] = -1;
        if (source.kind == Source::Kind::More && at < out.axis.size()) out.axis[at] = 1;
    }
    return out;
}

view::Box Touch::freeArea() const {
    if (!shown) return {};
    float left = 0, right = width_;
    for (const Key& key : keys_) {
        if (!available(key.action) || key.action == A::Pause || key.action == A::View) continue;
        if (key.x < width_ / 2) left = std::max(left, key.x + key.w);
        else right = std::min(right, key.x - key.w);
    }
    const auto& last = available(A::View) ? keys_.back() : keys_[10];
    const float top = last.y + last.h;
    return {left, top, right - left, height_ - top};
}

void Touch::draw(view::Flat& flat, const view::Picture* fire, const view::Picture* personal) const {
    if (!shown || width_ <= 0 || height_ <= 0) return;
    using S = view::Flat::Symbol;
    const int width = static_cast<int>(width_), height = static_cast<int>(height_);
    const float u = keys_[0].w / 135;
    for (const auto& [action, x, y, w, h, finger] : keys_) {
        if (!available(action)) continue;
        const float alpha = std::min(.95f, opacity_ / 100.0f + (finger ? .22f : 0));
        view::Colour tint{.65f,.76f,1,alpha};
        S icon = S::None;
        const view::Picture* weapon = nullptr;
        switch (action) {
            case A::Pause: icon = S::Pause; break;
            case A::View: icon = S::Camera; break;
            case A::Ahead: icon = S::Stick; tint = {.23f,.88f,.79f,alpha}; break;
            case A::Horn: icon = S::Horn; break;
            case A::Shout: icon = S::Shout; break;
            case A::Weapon: weapon = fire; icon = S::Target; tint = {1,.72f,.18f,alpha}; break;
            case A::OwnWeapon: weapon = personal; icon = S::Throw; tint = {1,.52f,.39f,alpha}; break;
            case A::Boost: icon = S::Boost; tint = {.59f,.93f,.31f,alpha}; break;
            case A::StuntUp: icon = S::Up; break;
            case A::StuntDown: icon = S::Down; break;
            case A::StuntLeft: icon = S::Left; break;
            case A::StuntRight: icon = S::Right; break;
            default: continue;
        }
        if (finger) for (size_t i = 0; i < 3; ++i) tint[i] += .35f * (1 - tint[i]);
        flat.badge({x-w, y-h, 2*w, 2*h}, 6*u, tint, weapon ? S::None : icon, width, height);
        if (weapon) {
            const float r = .67f*w;
            flat.draw(*weapon, {x-r, y-r, 2*r, 2*r}, {.colour = {1,1,1,std::min(1.0f, alpha+.23f)}}, width, height);
        }
        if (action == A::Ahead) {
            const float r = w/3, length = std::max(1.0f, std::hypot(horizontal_, vertical_));
            const float travel = (w-r-6*u) / length;
            flat.badge({x+horizontal_*travel-r, y+vertical_*travel-r, 2*r, 2*r}, 5*u, {.1f,.33f,.41f,alpha+.05f}, S::None, width, height);
        }
    }
}

}  // namespace rerun::shell
