#include "shell/talk.h"

#include <algorithm>
#include <cmath>

namespace rerun::shell {
namespace {
constexpr float kScale = 0.75f, kFrame = 8, kSide = 34, kIn = 14;  // kSide: the arrows and the slider between them; kIn: a message's further lines
constexpr size_t kMost = 1000;
}  // namespace

void Talk::hear(const std::vector<Line>& said) {
    if (said.empty() || said == last_) return;
    // The room forgets its first lines while new ones come: how far the last list has moved up
    size_t moved = 0;
    while (moved < last_.size() && (last_.size() - moved > said.size() || !std::equal(last_.begin() + static_cast<ptrdiff_t>(moved), last_.end(), said.begin()))) moved++;
    all_.insert(all_.end(), said.begin() + static_cast<ptrdiff_t>(last_.size() - moved), said.end());
    last_ = said;
    for (; all_.size() > kMost; gone_++) all_.pop_front();
    while (!rows_.empty() && rows_.front().line < gone_) rows_.pop_front();
    up_ = std::min(up_, most());
}

void Talk::scroll(int lines) {
    up_ = std::clamp(up_ + lines, 0, most());
    if (!up_) unseen_ = false;
}

bool Talk::tap(float x, float y) {
    if (x < left_ || x >= right_ || y < kTop || y >= kBottom) return false;
    page(y < (kTop + kBottom) / 2 ? 1 : -1);
    return true;
}

void Talk::write(const Canvas& canvas, size_t line) {
    const Line& said = all_[line - gone_];
    const std::string words = canvas.wrapped(said.account + ": " + said.text, wide_, kScale, true);
    for (size_t from = 0; from != std::string::npos;) {
        const size_t end = words.find('\n', from);
        rows_.push_back({line, from > 0, words.substr(from, end == std::string::npos ? end : end - from)});
        from = end == std::string::npos ? end : end + 1;
    }
}

void Talk::draw(Canvas& canvas, float left, float right, const std::string& self, double now) {
    left_ = left, right_ = right;
    const float wide = right - left - 2 * kFrame - kSide - 14 - kIn;
    if (wide != wide_ || canvas.originalLetters() != original_) wide_ = wide, original_ = canvas.originalLetters(), rows_.clear(), written_ = 0;
    const size_t before = rows_.size();
    for (written_ = std::max(written_, gone_); written_ < gone_ + all_.size(); written_++) write(canvas, written_);
    // Whoever reads older lines goes on reading them
    if (up_ && before && rows_.size() > before) up_ += static_cast<int>(rows_.size() - before), unseen_ = true;
    up_ = std::clamp(up_, 0, most());

    canvas.area(left, kTop, right, kBottom, colour::kPanel);
    canvas.area(left + kFrame, kTop + kFrame, right - kFrame, kBottom - 2, colour::kDarkGreen);
    const auto last = static_cast<int>(rows_.size()) - up_;
    float y = kBottom - 6 - kEach;
    for (int i = last - 1; i >= std::max(0, last - kLines); i--, y -= kEach) {
        const Row& row = rows_[static_cast<size_t>(i)];
        const bool own = all_[row.line - gone_].account == self;
        canvas.text(row.words, own ? colour::kWhite : colour::kGreen, left + kFrame + 8 + (row.goesOn ? kIn : 0), y - 5, {.scale = kScale, .small = true, .maxWidth = wide_});
    }
    if (!most()) return;

    const float middle = right - kFrame - kSide / 2, high = canvas.touching ? 26 : 48, top = kTop + kFrame + high, bottom = kBottom - 2 - high;
    const bool older = up_ < most(), newer = up_ > 0;
    const auto arrow = [&](float at, float turn, bool there, bool shines) {
        const float light = shines ? 0.65f + 0.35f * static_cast<float>(std::sin(now * 8)) : 1;
        const auto part = [&](float v) { return static_cast<Argb>(v * light); };
        canvas.turned("miscarrow-on", middle, at, 10, 10, {.colour = there ? 0xff000000 | part(255) << 16 | part(255) << 8 | part(255) : 0xff505050, .turn = turn});
    };
    arrow(kTop + kFrame + 13, 1.5707963f, older, false);
    arrow(kBottom - 15, -1.5707963f, newer, unseen_);
    if (!canvas.touching) {
        const auto family = canvas.buttons.family;
        const bool keys = family == input::Family::Keyboard;
        canvas.button(keys ? Source::key(SDL_SCANCODE_PAGEUP) : Source::button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), family, middle, kTop + kFrame + 35, 11, older ? colour::kWhite : colour::kDisabled);
        canvas.button(keys ? Source::key(SDL_SCANCODE_PAGEDOWN) : Source::button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER), family, middle, kBottom - 37, 11, newer ? colour::kWhite : colour::kDisabled);
    }
    // The slider: which part of everything is on the board
    const float all = static_cast<float>(rows_.size()), room = bottom - top, part = std::max(12.0f, room * kLines / all);
    const float from = top + (room - part) * static_cast<float>(most() - up_) / static_cast<float>(most());
    canvas.area(middle - 3, top, middle + 3, bottom, colour::kPanel);
    canvas.area(middle - 3, from, middle + 3, from + part, colour::kGreen);
}

}  // namespace rerun::shell
