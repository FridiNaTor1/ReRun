#include "shell/canvas.h"

#include <algorithm>
#include <set>

#include "platform/log.h"
#include "prompts/prompts.h"

namespace rerun::shell {
namespace {

view::Colour colourOf(Argb c) {
    const auto part = [&](int shift) { return static_cast<float>(c >> shift & 0xff) / 255; };
    return {part(16), part(8), part(0), part(24)};
}

// The buttons in a line. Each takes as much as the original leaves for its A in "PRESS A TO JOIN"
constexpr std::pair<std::string_view, Menu> kMarks[] = {{"{accept}", Menu::Accept}, {"{back}", Menu::Back}, {"{again}", Menu::Again}, {"{start}", Menu::Start},
                                                           {"{friends}", Menu::Friends}};
constexpr float kMark = 34, kMarkHalf = 16, kMarkMiddle = 22.5f;

// `words` for what stands between the buttons, `mark` for each of them
template <class Words, class Mark>
void eachPart(std::string_view line, Words&& words, Mark&& mark) {
    size_t from = 0;
    for (size_t at = line.find('{'); at != std::string_view::npos; at = line.find('{', at + 1))
        for (const auto& [name, which] : kMarks)
            if (line.substr(at).starts_with(name)) {
                if (at > from) words(line.substr(from, at - from));
                mark(which);
                from = at + name.size(), at = from - 1;
                break;
            }
    if (from < line.size()) words(line.substr(from));
}

}  // namespace

void Canvas::size(int width, int height) {
    width_ = width, height_ = height;
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    scale_ = std::min(w / 640, h / 480);
    away_ = {(w - 640 * scale_) / 2, (h - 480 * scale_) / 2};
}

void Canvas::wall() {
    constexpr float kFirst = 36, kEach = 200, kHalf = 16, kHigh = 120;  // the first seam's way from the 4:3 part, from one to the next
    background(colour::kPage);
    for (float away = kFirst; -away + kHalf > left(); away += kEach)
        for (const float x : {-away, 640 + away})
            picture("wall-seam", x - kHalf, top(), x + kHalf, bottom(), {.part = {0, top() / kHigh, 1, bottom() / kHigh}, .repeat = true});
}

Canvas Canvas::within(float left, float top, float scale) const {
    Canvas out = *this;
    out.away_ = {away_[0] + left * scale_, away_[1] + top * scale_};
    out.scale_ = scale_ * scale;
    return out;
}

view::Box Canvas::box(float left, float top, float right, float bottom) const {
    return {away_[0] + left * scale_, away_[1] + top * scale_, (right - left) * scale_, (bottom - top) * scale_};
}

void Canvas::area(float left, float top, float right, float bottom, Argb colour) {
    flat_.fill(box(left, top, right, bottom), colourOf(colour), width_, height_);
}

void Canvas::picture(const std::string& name, float left, float top, float right, float bottom, const Look& look) {
    const view::Picture* picture = name.find('\\') == std::string::npos ? flat_.texture(data_, name) : &flat_.picture(name);
    if (!picture) {
        static std::set<std::string> told;
        if (told.insert(name).second) log::print("menus: there is no picture %s", name.c_str());
        return;
    }
    view::Flat::Style style;
    style.colour = colourOf(look.colour);
    style.part = {look.part[0], look.part[1], look.part[2] - look.part[0], look.part[3] - look.part[1]};
    style.turn = look.turn;
    style.repeat = look.repeat, style.solid = look.solid, style.add = look.add, style.key = look.key;
    flat_.draw(*picture, box(left, top, right, bottom), style, width_, height_);
}

void Canvas::turned(const std::string& name, float x, float y, float halfWidth, float halfHeight, const Look& look) {
    picture(name, x - halfWidth, y - halfHeight, x + halfWidth, y + halfHeight, look);
}

const std::string& Canvas::sheet(const std::string& name) {
    if (!flat_.has(name)) flat_.add(name, input::promptSheet(name));
    return name;
}

bool Canvas::button(Source source, input::Family family, float x, float y, float half, Argb colour, float turn) {
    const std::optional<input::Prompt> prompt = input::promptOf(source, family);
    if (prompt) turned(sheet(prompt->sheet), x, y, half * turn, half, {.colour = colour, .part = prompt->part});
    return prompt.has_value();
}

void Canvas::pad(input::Family family, float left, float top, float width, float height, Argb colour) {
    if (const std::optional<input::PadPicture> pad = input::padPictureOf(family)) picture(sheet(pad->sheet), left, top, left + width, top + height, {.colour = colour});
}

void Canvas::button(Menu which, float x, float y, float half, Argb colour) {
    if (touching) return;
    constexpr std::array kKeys{SDL_SCANCODE_RETURN, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_R, SDL_SCANCODE_RETURN, SDL_SCANCODE_F};
    constexpr std::array kPad{SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_LEFTSHOULDER};
    const auto at = static_cast<size_t>(which);
    button(buttons.family == input::Family::Keyboard ? Source::key(kKeys[at]) : Source::button(kPad[at]), buttons.family, x, y, half, colour, buttons.turned);
}

void Canvas::line(float x0, float y0, float x1, float y1, float wide, Argb colour) {
    const float x = x1 - x0, y = y1 - y0, length = std::sqrt(x * x + y * y);
    flat_.fill(box((x0 + x1 - length) / 2, (y0 + y1 - wide) / 2, (x0 + x1 + length) / 2, (y0 + y1 + wide) / 2), colourOf(colour), width_, height_, std::atan2(y, x));
}

void Canvas::whole(const std::string& path) { flat_.draw(flat_.picture(path), box(0, 0, 640, 480), width_, height_); }

void Canvas::text(std::string_view lines, Argb colour, float x, float y, const Write& write) {
    view::Text::Style style;
    style.scale = write.scale * scale_, style.wide = fit(lines, write), style.shadow = write.shadow, style.colour = colourOf(colour);
    view::Text& font = write.small ? small_ : font_;
    const float high = font.line() * write.scale * write.apart;
    style.key = write.key;
    while (true) {
        const size_t end = lines.find('\n');
        const std::string_view line = lines.substr(0, end);
        const float wider = write.scale * style.wide;
        float from = write.centred ? x - wide(font, line) * wider / 2 : x;
        eachPart(line, [&](std::string_view words) {
            font.draw(words, away_[0] + from * scale_, away_[1] + y * scale_, style, width_, height_);
            from += font.size(words)[0] * wider;
        }, [&](Menu which) {
            if (touching) return;
            button(which, from + kMark / 2 * wider, y + kMarkMiddle * write.scale, kMarkHalf * write.buttonScale * std::min(write.scale, wider));
            from += kMark * wider;
        });
        if (end == std::string_view::npos) return;
        lines.remove_prefix(end + 1);
        y += high;
        if (style.key) style.key++;
    }
}

float Canvas::wide(const view::Text& font, std::string_view line) const {
    float out = 0;
    eachPart(line, [&](std::string_view words) { out += font.size(words)[0]; }, [&](Menu) { if (!touching) out += kMark; });
    return out;
}

std::array<float, 2> Canvas::textSize(std::string_view lines, float scale, bool small) const {
    const view::Text& font = small ? small_ : font_;
    const float high = font.size(lines)[1];
    float most = 0;
    for (size_t end = 0; end != std::string_view::npos; lines.remove_prefix(end == std::string_view::npos ? 0 : end + 1)) end = lines.find('\n'), most = std::max(most, wide(font, lines.substr(0, end)));
    return {most * scale, high * scale};
}

std::string Canvas::wrapped(std::string_view text, float most, float scale, bool small) const {
    std::string out, line;
    const auto fits = [&](const std::string& words) { return textSize(words, scale, small)[0] <= most; };
    const auto end = [&] { out += line + "\n", line.clear(); };
    for (size_t at = 0; at < text.size();) {
        const size_t space = std::min(text.find_first_of(" \n", at), text.size());
        std::string word(text.substr(at, space - at));
        at = space + 1;
        if (!line.empty() && !fits(line + " " + word)) end();
        if (!line.empty()) line += " ";
        while (!fits(line + word)) {
            size_t n = 0;
            for (size_t next = 0; next < word.size(); n = next) {
                do next++;
                while (next < word.size() && (static_cast<uint8_t>(word[next]) & 0xc0) == 0x80);
                if (n && !fits(line + word.substr(0, next))) break;
            }
            if (n >= word.size()) break;
            // Japanese: no line begins with a full stop, a comma or the like; the letter before it comes along
            constexpr std::string_view kNever = "\u3002\u3001\uff01\uff1f\u300d\uff09\u30fc\u3083\u3085\u3087\u3063\u30e3\u30e5\u30e7\u30c3\u30a3\u30a7";
            for (size_t cut = n; cut >= 6 && word.size() - cut >= 3 && uint8_t(word[cut]) >= 0xe3 && kNever.find(word.substr(cut, 3)) != kNever.npos;) {
                do cut--;
                while ((static_cast<uint8_t>(word[cut]) & 0xc0) == 0x80);
                n = cut;
            }
            line += word.substr(0, n), word.erase(0, n), end();
        }
        line += word;
        if (space < text.size() && text[space] == '\n') end();
    }
    return out + line;
}

float Canvas::fit(std::string_view lines, const Write& write) const {
    if (write.maxWidth <= 0) return write.wide;
    const float width = textSize(lines, write.scale, write.small)[0];
    return width * write.wide > write.maxWidth ? write.maxWidth / width : write.wide;
}

}  // namespace rerun::shell
