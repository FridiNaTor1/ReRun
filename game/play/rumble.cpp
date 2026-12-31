#include "play/rumble.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "platform/input.h"
#include "play/controls.h"

namespace rerun::play {
namespace {

// 0x192630: a pad that nobody has touched for so long does not shake
constexpr float kUntouched = 6, kTouched = 0.5f;

// Weaker than a quarter no motor turns: whatever is asked for begins there
uint16_t motor(float strength) {
    const double part = strength > 0 ? 0.75 * static_cast<double>(strength) + 0.25 : 0.0;
    return static_cast<uint16_t>(std::clamp(std::llrint(part * 65535.0), 0LL, 0xffffLL));
}
bool near(uint16_t a, uint16_t b) { return std::abs(a - b) <= 0x400; }

}  // namespace

void Rumble::ask(uint8_t rank, float strong, float weak, float seconds, uint32_t now) {
    if (rank < rank_) return;
    const uint16_t a = motor(strong), b = motor(weak);
    if (!near(a, strong_) || !near(b, weak_)) {
        if (rank == rank_) return;
        strong_ = a, weak_ = b;
    }  // nearly the same goes on as it is, only for longer
    rank_ = rank;
    until_ = now + static_cast<uint32_t>(std::llrint(static_cast<double>(std::max(seconds, 0.125f)) * 1000.0));
}

void Rumble::step(uint32_t now) {
    if (until_ < now) stop();
}

void Rumble::stop() { strong_ = weak_ = 0, until_ = kNever, rank_ = 0; }

void Motors::begin() {
    stop();
    byKeys_ = input::lastUsed() == input::kKeyboard;
    pads_.assign(input::pads().size(), Pad{.touched = byKeys_ ? -std::numeric_limits<float>::infinity() : 0.0f});
}

void Motors::step(std::span<const world::Shaken> shaken, std::span<const match::Seat> seats, const shell::ControlSettings& settings, bool wanted, float seconds) {
    const std::vector<input::Pad>& all = input::pads();
    pads_.resize(all.size(), Pad{.touched = seconds});  // plugged in just now
    for (size_t i = 0; i < all.size(); i++) {
        const auto moved = [&](float v) { return std::abs(outsideDeadZone(v, settings.deadZone)) > kTouched; };
        if (std::any_of(all[i].axis.begin(), all[i].axis.end(), moved) || std::any_of(all[i].button.begin(), all[i].button.end(), [](bool b) { return b; })) pads_[i].touched = seconds;
    }
    if (wanted)
        for (const world::Shaken& s : shaken)
            for (const match::Seat& seat : seats) {
                if (seat.player != s.player) continue;
                const std::optional<size_t> pad = padOf(static_cast<size_t>(seat.pad), settings);
                if (pad && seconds < pads_[*pad].touched + kUntouched) pads_[*pad].rumble.ask(s.rank, s.strong, s.weak, s.seconds, SDL_GetTicks());
            }
    look();
}

void Motors::look() {
    for (Pad& pad : pads_) pad.rumble.step(SDL_GetTicks());
    tell();
}

void Motors::stop() {
    for (Pad& pad : pads_) pad.rumble.stop();
    tell();
}

void Motors::tell() {
    for (size_t i = 0; i < pads_.size(); i++) {
        Pad& pad = pads_[i];
        const Rumble& r = pad.rumble;
        if (pad.strong == r.strong() && pad.weak == r.weak() && (pad.until == r.until() || (!r.strong() && !r.weak()))) continue;
        pad.strong = r.strong(), pad.weak = r.weak(), pad.until = r.until();
        const uint32_t now = SDL_GetTicks();
        input::shake(i, pad.strong, pad.weak, pad.until > now && (pad.strong || pad.weak) ? pad.until - now : 0);
    }
}

}  // namespace rerun::play
