#include "controls.h"

#include <cmath>

namespace rerun::ui {

using input::Family;
using input::Source;

void Controls::event(const SDL_Event& event) {
    if (event.type == SDL_CONTROLLERBUTTONDOWN && event.cbutton.button < tapped_.size()) tapped_.set(event.cbutton.button);
    if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) clicked_ = true;
}

Intent Controls::read(SDL_Window* window, float unit, float pixels, float dt) {
    // What was pressed and let go of between two pictures counts too
    const auto held = [](SDL_Scancode key) { return input::held(key) || input::pressed(key); };
    Intent out;
    int x = 0, y = 0, page = 0;
    bool accept = held(SDL_SCANCODE_RETURN) || held(SDL_SCANCODE_KP_ENTER) || held(SDL_SCANCODE_SPACE), back = held(SDL_SCANCODE_ESCAPE) || held(SDL_SCANCODE_BACKSPACE) || held(SDL_SCANCODE_AC_BACK), more = held(SDL_SCANCODE_TAB);
    if (held(SDL_SCANCODE_LALT) || held(SDL_SCANCODE_RALT)) accept = more = false;  // Alt+Enter is the window's
    x += held(SDL_SCANCODE_RIGHT) - held(SDL_SCANCODE_LEFT), y += held(SDL_SCANCODE_DOWN) - held(SDL_SCANCODE_UP);
    page += held(SDL_SCANCODE_PAGEDOWN) - held(SDL_SCANCODE_PAGEUP);
    for (const input::Pad& pad : input::pads()) {
        auto down = pad.button;
        for (size_t i = 0; i < down.size(); i++) down[i] |= tapped_.test(i);
        const float sx = pad.axis[SDL_CONTROLLER_AXIS_LEFTX], sy = pad.axis[SDL_CONTROLLER_AXIS_LEFTY], look = pad.axis[SDL_CONTROLLER_AXIS_RIGHTY];
        if (std::abs(sx) > 0.55f && std::abs(sx) > std::abs(sy)) x += sx > 0 ? 1 : -1;
        if (std::abs(sy) > 0.55f && std::abs(sy) >= std::abs(sx)) y += sy > 0 ? 1 : -1;
        x += down[SDL_CONTROLLER_BUTTON_DPAD_RIGHT] - down[SDL_CONTROLLER_BUTTON_DPAD_LEFT];
        y += down[SDL_CONTROLLER_BUTTON_DPAD_DOWN] - down[SDL_CONTROLLER_BUTTON_DPAD_UP];
        page += down[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] - down[SDL_CONTROLLER_BUTTON_LEFTSHOULDER];
        accept |= down[SDL_CONTROLLER_BUTTON_A] || down[SDL_CONTROLLER_BUTTON_START];
        back |= down[SDL_CONTROLLER_BUTTON_B];
        more |= down[SDL_CONTROLLER_BUTTON_X];
        if (std::abs(look) > 0.25f) out.scroll += (look > 0 ? look - 0.25f : look + 0.25f) * 26 * dt;
    }
    const input::Mouse& mouse = input::mouse();
    out.scroll -= mouse.wheel * 3;
    const bool click = mouse.button[1] || clicked_;
    tapped_.reset(), clicked_ = false;
    back |= mouse.button[4];
    if (waits_) {
        waits_ = accept || back || more || click || x || y;
        acceptHeld_ = accept, backHeld_ = back, moreHeld_ = more, clickHeld_ = click, heldX_ = x, heldY_ = y, heldPage_ = page;
        waitX_ = waitY_ = waitPage_ = 0.4f;
        if (waits_) return out;
    }
    const auto step = [dt](int now, int& before, float& wait) {
        now = (now > 0) - (now < 0);
        if (now != before) {
            before = now, wait = 0.38f;
            return now;
        }
        if (!now || (wait -= dt) > 0) return 0;
        wait += 0.09f;
        return now;
    };
    out.x = step(x, heldX_, waitX_), out.y = step(y, heldY_, waitY_), out.page = step(page, heldPage_, waitPage_);
    out.accept = accept && !acceptHeld_, out.back = back && !backHeld_, out.more = more && !moreHeld_, out.click = click && !clickHeld_;
    acceptHeld_ = accept, backHeld_ = back, moreHeld_ = more, clickHeld_ = click;
    if (window) {
        int px = 0, py = 0;
        SDL_GetMouseState(&px, &py);
        const Vec at{static_cast<float>(px) * pixels / unit, static_cast<float>(py) * pixels / unit};
        out.pointerMoved = mouse.x != 0 || mouse.y != 0;
        if (out.pointerMoved || out.click) pointer_ = at;
        out.pointer = pointer_, out.pointerHeld = click;
    }
    out.any = out.x || out.y || out.page || out.accept || out.back || out.more || out.click;
    return out;
}

Family Controls::family() const {
    if (shows_) return shown_;
    const int last = input::lastUsed();
    return last >= 0 && last < static_cast<int>(input::pads().size()) ? input::pads()[static_cast<size_t>(last)].family : Family::Keyboard;
}

Source Controls::source(Button button) const {
    const bool keys = family() == Family::Keyboard;
    switch (button) {
        case Button::Accept: return keys ? Source::key(SDL_SCANCODE_RETURN) : Source::button(SDL_CONTROLLER_BUTTON_A);
        case Button::Back: return keys ? Source::key(SDL_SCANCODE_ESCAPE) : Source::button(SDL_CONTROLLER_BUTTON_B);
        case Button::More: return keys ? Source::key(SDL_SCANCODE_TAB) : Source::button(SDL_CONTROLLER_BUTTON_X);
        case Button::Move: return keys ? Source::mouse(1) : input::kCross;
        case Button::Change: return keys ? Source::key(SDL_SCANCODE_RIGHT) : input::kCross;
        case Button::Pages: return keys ? Source::key(SDL_SCANCODE_PAGEDOWN) : Source::button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    }
    return {};
}

void Controls::picture(Paint& paint, Button button, Vec middle, float size) {
    const auto prompt = input::promptOf(source(button), family());
    if (!prompt) return;
    auto& sheet = sheets_[prompt->sheet];
    if (!sheet.texture) sheet = paint.load(input::promptSheet(prompt->sheet), prompt->sheet);
    const auto& a = prompt->part;
    paint.picturePart(sheet, a[0], a[1], a[2] - a[0], a[3] - a[1], middle - Vec{size / 2, size / 2}, size, size);
}

}  // namespace rerun::ui
