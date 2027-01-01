#include "play/controls.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace rerun::play {
namespace {

using match::PlayerInput;
using shell::Action;
using shell::Bindings;
using shell::Source;

// 0x183fb0: whatever is bound to the same thing is added, and never goes over 1
struct Axes {
    float thrust = 0, turn = 0, pitch = 0, reverse = 0;

    static void add(float& to, float value) { to = std::clamp(to + value, -1.0f, 1.0f); }
    PlayerInput input(uint16_t buttons) const {
        PlayerInput out;
        out.thrust = PlayerInput::axis(thrust), out.turn = PlayerInput::axis(turn);
        out.pitch = PlayerInput::axis(pitch), out.reverse = PlayerInput::axis(reverse);
        out.buttons = buttons;
        return out;
    }
};

int16_t sum(int16_t a, int16_t b) {
    return static_cast<int16_t>(std::clamp<int>(a + b, -PlayerInput::kFull, PlayerInput::kFull));
}

bool ofAxis(const Source& s) { return s.kind == Source::Kind::More || s.kind == Source::Kind::Less; }

// 0 to 1
float valueOf(const Source& s, const input::Pad& pad, int deadZone) {
    const auto at = static_cast<size_t>(s.code);
    if (s.kind == Source::Kind::Button) return at < pad.button.size() && pad.button[at] ? 1.0f : 0.0f;
    if (!ofAxis(s) || at >= pad.axis.size()) return 0;
    return std::max(outsideDeadZone(s.kind == Source::Kind::More ? pad.axis[at] : -pad.axis[at], deadZone), 0.0f);
}

bool isDown(const Source& s) {
    if (s.kind == Source::Kind::Key) return input::held(static_cast<SDL_Scancode>(s.code));
    return s.kind == Source::Kind::Mouse && input::mouse().button[static_cast<size_t>(s.code)];
}

// What a button does; one half of an axis is one too, from its middle on
constexpr std::pair<Action, uint16_t> kButtons[] = {
    {Action::OwnWeapon, PlayerInput::kPersonalWeapon}, {Action::Weapon, PlayerInput::kWeapon}, {Action::Shout, PlayerInput::kTaunt}, {Action::Horn, PlayerInput::kHorn}};
constexpr float kPressed = 0.5f;
// A pad's button to the side is a shoulder button, which waits for the other one. Else a stunt begins when the stick is nearly at its end and is over when it is nearly back (more than 0.875 from where it was last)
constexpr std::pair<Action, uint16_t> kStunts[] = {{Action::StuntUp, PlayerInput::kStuntUp}, {Action::StuntDown, PlayerInput::kStuntDown}, {Action::StuntLeft, PlayerInput::kStuntLeft},
                                                   {Action::StuntRight, PlayerInput::kStuntRight}, {Action::Boost, PlayerInput::kBoost}};
constexpr float kBegins = 0.875f, kEnds = 0.125f;

template <class Value>
uint16_t buttonsOf(const Bindings& bindings, const Value& value, StuntsBefore before) {
    uint16_t out = 0;
    for (const auto& [action, bit] : kButtons)
        for (const Source& s : bindings[action])
            if (value(s) >= kPressed) out |= bit;
    if (!before) return out;
    for (const auto& [action, bit] : kStunts)
        for (const Source& s : bindings[action]) {
            const bool shoulder = s.kind == Source::Kind::Button && (action == Action::StuntLeft || action == Action::StuntRight);
            uint16_t to = bit;
            if (shoulder) to = action == Action::StuntLeft ? PlayerInput::kShoulderLeft : PlayerInput::kShoulderRight;
            if (value(s) > (*before & to ? kEnds : kBegins)) out |= to;
        }
    return out;
}

// What does a stunt does not tilt the car, too
bool tilts(const Source& s, const Bindings& bindings, StuntsBefore before) {
    return !before || std::none_of(std::begin(kStunts), std::end(kStunts), [&](const auto& stunt) { return bindings[stunt.first][0] == s || bindings[stunt.first][1] == s; });
}

}  // namespace

float outsideDeadZone(float value, int deadZone) {
    const float over = std::abs(value) - static_cast<float>(deadZone) / 100;
    return over > 0 ? std::copysign(over * (100.0f / static_cast<float>(100 - deadZone)), value) : 0.0f;
}

PlayerInput fromPad(const input::Pad& pad, const Bindings& bindings, int deadZone, StuntsBefore before) {
    const auto value = [&](const Source& s) { return valueOf(s, pad, deadZone); };
    // Sticks and triggers first, as in the original's settings
    Axes axes;
    const auto each = [&](bool axis, auto&& does) {
        for (const auto& [action, to, way] : {std::tuple{Action::Back, &axes.reverse, 1.0f}, std::tuple{Action::Ahead, &axes.thrust, 1.0f}, std::tuple{Action::Left, &axes.turn, 1.0f},
                                              std::tuple{Action::Right, &axes.turn, -1.0f}, std::tuple{Action::NoseUp, &axes.pitch, 1.0f}, std::tuple{Action::NoseDown, &axes.pitch, -1.0f}})
            for (const Source& s : bindings[action])
                if (s && ofAxis(s) == axis && (to != &axes.pitch || tilts(s, bindings, before))) does(action, *to, way, value(s));
    };
    each(true, [](Action, float& to, float way, float v) { Axes::add(to, way * v); });
    // A button, the original's cross, drives only while nothing else does, and back is a thrust backwards there; it comes first
    each(false, [&](Action action, float& to, float way, float v) {
        if (action != Action::Ahead && action != Action::Back) return Axes::add(to, way * v);
        if (std::abs(axes.thrust) < 0.125f && std::abs(axes.reverse) < 0.125f) Axes::add(axes.thrust, action == Action::Ahead ? v : -v);
    });
    uint16_t buttons = buttonsOf(bindings, value, before);
    for (const auto which : {SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_START,
                             SDL_CONTROLLER_BUTTON_BACK})
        if (pad.button[static_cast<size_t>(which)]) buttons |= PlayerInput::kSkip;
    return axes.input(buttons);
}

PlayerInput fromKeys(const Bindings& bindings, StuntsBefore before) {
    const auto value = [](const Source& s) { return isDown(s) ? 1.0f : 0.0f; };
    const auto any = [&](Action action) {
        const bool nose = action == Action::NoseUp || action == Action::NoseDown;
        float out = 0;
        for (const Source& s : bindings[action])
            if (!nose || tilts(s, bindings, before)) out = std::max(out, value(s));
        return out;
    };
    Axes axes;
    axes.thrust = any(Action::Ahead), axes.reverse = any(Action::Back);
    axes.turn = any(Action::Left) - any(Action::Right), axes.pitch = any(Action::NoseUp) - any(Action::NoseDown);
    uint16_t buttons = buttonsOf(bindings, value, before);
    if (input::held(SDL_SCANCODE_RETURN) || input::held(SDL_SCANCODE_ESCAPE) || input::held(SDL_SCANCODE_SPACE)) buttons |= PlayerInput::kSkip;
    return axes.input(buttons);
}

PlayerInput both(const PlayerInput& a, const PlayerInput& b) {
    PlayerInput out;
    out.thrust = sum(a.thrust, b.thrust), out.turn = sum(a.turn, b.turn);
    out.pitch = sum(a.pitch, b.pitch), out.reverse = sum(a.reverse, b.reverse);
    out.cameraX = sum(a.cameraX, b.cameraX), out.cameraY = sum(a.cameraY, b.cameraY);
    out.buttons = a.buttons | b.buttons;
    return out;
}

std::optional<size_t> padOf(size_t seat, const shell::ControlSettings& settings) {
    const size_t before = settings.keyboardAlone ? 1 : 0;
    if (seat < before || seat - before >= input::pads().size() || input::pads()[seat - before].id < 0) return std::nullopt;
    return seat - before;
}

PlayerInput Controls::now(size_t seat) const {
    const std::optional<size_t> at = padOf(seat, *settings_);
    const StuntsBefore before = overdrive ? StuntsBefore(held_[seat]) : std::nullopt;
    const PlayerInput pad = at ? fromPad(input::pads()[*at], settings_->pad, settings_->deadZone, before) : PlayerInput{};
    return seat == 0 ? both(pad, fromKeys(settings_->keys, before)) : pad;
}

void Controls::look() {
    for (size_t i = 0; i < pressed_.size(); i++) held_[i] = now(i).buttons, pressed_[i] |= held_[i];
}

std::vector<PlayerInput> Controls::take() {
    std::vector<PlayerInput> out;
    for (size_t i = 0; i < pressed_.size(); i++) {
        out.push_back(now(i));
        out.back().buttons |= pressed_[i];
    }
    drop();
    return out;
}

void Controls::drop() { std::fill(pressed_.begin(), pressed_.end(), uint16_t{0}); }

void addHands(std::span<shell::Hands> hands, const shell::ControlSettings& settings) {
    using shell::Hands;
    if (hands.empty()) return;
    // In a match, by the bindings; `leaves` is what always leads out if it is free
    const auto inMatch = [](Hands& h, const Bindings& bindings, Source leaves, const auto& down) {
        const auto any = [&](Action action) { return std::any_of(bindings[action].begin(), bindings[action].end(), down); };
        h.start |= any(Action::Pause) || (down(leaves) && !bindings.doing(leaves));
        h.help |= any(Action::Layout), h.radar |= any(Action::Heads), h.view |= any(Action::View);
    };
    Hands& first = hands[0];
    first.there = true;
    const bool alt = input::held(SDL_SCANCODE_LALT) || input::held(SDL_SCANCODE_RALT);  // with Enter: the window's size
    const auto key = [](SDL_Scancode k) { return input::held(k) || input::pressed(k); };
    first.up |= key(SDL_SCANCODE_UP), first.down |= key(SDL_SCANCODE_DOWN), first.left |= key(SDL_SCANCODE_LEFT), first.right |= key(SDL_SCANCODE_RIGHT);
    first.accept |= (key(SDL_SCANCODE_RETURN) && !alt) || key(SDL_SCANCODE_SPACE);
    first.back |= key(SDL_SCANCODE_ESCAPE) || key(SDL_SCANCODE_BACKSPACE);
    first.again |= key(SDL_SCANCODE_R);
    first.friends |= key(SDL_SCANCODE_F);
    first.older |= key(SDL_SCANCODE_Q) || key(SDL_SCANCODE_PAGEUP), first.newer |= key(SDL_SCANCODE_E) || key(SDL_SCANCODE_PAGEDOWN);
    inMatch(first, settings.keys, Source::key(SDL_SCANCODE_ESCAPE),
            [&](const Source& s) { return isDown(s) || (s.kind == Source::Kind::Key && input::pressed(static_cast<SDL_Scancode>(s.code))); });
    for (size_t i = 0; i < hands.size(); i++) {
        const std::optional<size_t> at = padOf(i, settings);
        if (i) hands[i].there = at.has_value();
        if (!at) continue;
        const input::Pad& pad = input::pads()[*at];
        Hands& h = hands[i];
        const auto button = [&](SDL_GameControllerButton b) { return pad.button[static_cast<size_t>(b)]; };
        h.up |= button(SDL_CONTROLLER_BUTTON_DPAD_UP), h.down |= button(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        h.left |= button(SDL_CONTROLLER_BUTTON_DPAD_LEFT), h.right |= button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        // The original's menus take X as A and Y as B (0x184830)
        h.accept |= button(SDL_CONTROLLER_BUTTON_A) || button(SDL_CONTROLLER_BUTTON_X) || button(SDL_CONTROLLER_BUTTON_START);
        h.key |= button(SDL_CONTROLLER_BUTTON_A), h.done |= button(SDL_CONTROLLER_BUTTON_START);
        h.back |= button(SDL_CONTROLLER_BUTTON_B) || button(SDL_CONTROLLER_BUTTON_Y) || button(SDL_CONTROLLER_BUTTON_BACK);
        h.again |= button(SDL_CONTROLLER_BUTTON_X) || button(SDL_CONTROLLER_BUTTON_BACK);
        h.friends |= button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        h.older |= button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), h.newer |= button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
        inMatch(h, settings.pad, Source::button(SDL_CONTROLLER_BUTTON_START), [&](const Source& s) { return valueOf(s, pad, settings.deadZone) >= kPressed; });
        for (const auto& [axis, less, more] : {std::tuple(SDL_CONTROLLER_AXIS_LEFTX, &Hands::left, &Hands::right), std::tuple(SDL_CONTROLLER_AXIS_LEFTY, &Hands::up, &Hands::down),
                                               std::tuple(SDL_CONTROLLER_AXIS_RIGHTX, &Hands::left, &Hands::right), std::tuple(SDL_CONTROLLER_AXIS_RIGHTY, &Hands::up, &Hands::down)}) {
            const float v = pad.axis[static_cast<size_t>(axis)];
            h.*less |= v < -0.5f, h.*more |= v > 0.5f;
        }
    }
}

bool Catcher::look(shell::Asked& asked) {
    using Of = shell::Asked::Of;
    const bool asks = asked.of != Of::Nothing && !asked.got;
    if (!asks && !waits_) return asks_ = false;
    std::vector<Source> now;
    for (int k = 1; k < SDL_NUM_SCANCODES; k++)
        if (input::held(static_cast<SDL_Scancode>(k)) || input::pressed(static_cast<SDL_Scancode>(k))) now.push_back(Source::key(static_cast<SDL_Scancode>(k)));
    for (size_t b = 1; b < input::mouse().button.size(); b++)
        if (input::mouse().button[b]) now.push_back(Source::mouse(static_cast<int>(b)));
    for (const input::Pad& pad : input::pads()) {
        for (size_t b = 0; b < pad.button.size(); b++)
            if (pad.button[b]) now.push_back(Source::button(static_cast<SDL_GameControllerButton>(b)));
        for (size_t a = 0; a < pad.axis.size(); a++)
            for (const Source& half : {Source::more(static_cast<SDL_GameControllerAxis>(a)), Source::less(static_cast<SDL_GameControllerAxis>(a))}) {
                // A stick that is let go swings back through the middle: what is down stays down until it is nearly at rest
                const bool was = std::find(down_.begin(), down_.end(), half) != down_.end();
                if (valueOf(half, pad, 0) > (was ? 0.3f : 0.6f)) now.push_back(half);
            }
    }
    if (!asks) {  // answered: until everything is let go. An old stick that never rests is not waited for
        std::erase_if(now, [&](const Source& s) { return ofAxis(s) && s != answer_; });
        down_ = std::move(now);
        return waits_ = !down_.empty();
    }
    if (std::exchange(asks_, true))
        for (const Source& s : now) {
            // Escape and Start: the page may take them as a no, whatever it has asked for
            const bool fits = s.ofPad() == (asked.of == Of::Pad) || s == Source::key(SDL_SCANCODE_ESCAPE) || s == Source::button(SDL_CONTROLLER_BUTTON_START);
            if (!fits || std::find(down_.begin(), down_.end(), s) != down_.end()) continue;
            asked.got = answer_ = s, asks_ = false;
            break;
        }
    down_ = std::move(now);
    return waits_ = true;
}

}  // namespace rerun::play
