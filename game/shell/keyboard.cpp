#include "shell/keyboard.h"

#include <algorithm>

#include "io/utf8.h"
#include "platform/input.h"

namespace rerun::shell {
namespace {

constexpr float kWide = 261, kScale = 0.875f, kThird = kWide / 3;
constexpr int kFirstRepeat = 11, kRepeat = 3;  // steps
constexpr long kShown = 24;
constexpr const char* kTyping[] = {"interfacetypea", "interfacetypeb", "interfacetypec"};
constexpr const char* kLayers[][3] = {{"ABC", "abc", "123"}, {"ABC", "abc", "#+="}};
constexpr Argb kField = 0xffc0c0c0, kLetters = 0xffc0c0c0, kChosen = 0xff55ad45;
constexpr float kFootTop = 405, kFootLayer = 155, kFootSend = 345;

bool isLetter(uint32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
bool isDigit(uint32_t c) { return c >= '0' && c <= '9'; }

}  // namespace

void Keyboard::open(Field field) {
    name.clear();
    field_ = field;
    layer_ = row_ = column_ = kept_ = held_ = 0;
    typed_ = -1, refused_ = false;
}

const char* Keyboard::nextLayer() const { return kLayers[ours()][(layer_ + 1) % layers()]; }

bool Keyboard::takes(uint32_t letter) const {
    constexpr std::string_view kInNames = "_-[]{}^|`";
    const bool plain = letter > ' ' && letter < 127;
    switch (field_) {
        case Field::Profile:
        case Field::Chat: return letter >= ' ' && letter != 127 && letter != 0xfffd;
        // An account from before today's rule may have one of the signs
        case Field::Name: return isLetter(letter) || isDigit(letter) || (plain && kInNames.find(static_cast<char>(letter)) != std::string_view::npos);
        case Field::NewName: return isLetter(letter) || isDigit(letter);
        case Field::Password: return plain;
        case Field::RoomPassword: return plain && letter != '~';  // the server takes that for an invitation
    }
    return false;
}

size_t Keyboard::limit() const { return field_ == Field::Profile ? 10 : field_ == Field::Chat ? 120 : field_ == Field::NewName ? 16 : 30; }

// Profiles limit the number of letters. The network limits bytes.
size_t Keyboard::used() const {
    if (field_ != Field::Profile) return name.size();
    return static_cast<size_t>(std::count_if(name.begin(), name.end(), [](unsigned char b) { return (b & 0xc0) != 0x80; }));
}

bool Keyboard::complete() const {
    if (field_ == Field::NewName) return name.size() >= 3 && isLetter(static_cast<unsigned char>(name[0]));
    return name.find_first_not_of(' ') != std::string::npos;
}

Keyboard::Place Keyboard::at(int row, int column) const {
    if (ours()) {
        if (row == 4) return {column == 0 ? Key::Back : column == 1 ? Key::Layer : Key::Done, 0, kThird};
        constexpr std::string_view kKeys[] = {"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", "abcdefghijklmnopqrstuvwxyz0123456789", "_-[]{}^|`!?.,:;'\"~@#$%&*+=/\\()<>"};
        const auto place = static_cast<size_t>(row * 9 + column);
        const std::string_view keys = kKeys[layer_];
        if (place >= keys.size() || !takes(static_cast<unsigned char>(keys[place]))) return {};
        return {Key::Letter, keys[place]};
    }
    constexpr const char* kRows[][4] = {{"ABCDEFGHI", "JKLMNO ", "PQRSTU<", "VWXYZ!>"}, {"abcdefghi", "jklmno ", "pqrstu<", "vwxyz?>"}, {"123456789", "0+-'_@ ", ".,:;(/<", ")#$%&*>"}};
    const char letter = kRows[layer_][row][column];
    if (letter == '<') return {Key::Back, 0, 87};
    if (letter == '>') return {Key::Done, 0, 87};
    return {Key::Letter, letter, letter == ' ' ? 87.0f : 29.0f};
}

void Keyboard::move(int way, bool vertical) {
    c.sounds.play("interfacetypescroll");
    if (!vertical) {
        const int count = columns(row_);
        do column_ = (column_ - way + count) % count;
        while (at(row_, column_).key == Key::None);
        kept_ = column_;
        return;
    }
    if (ours()) {
        const int wanted = row_ < 4 ? column_ : column_ == kept_ / 3 ? kept_ : column_ * 3 + 1;
        while (true) {
            row_ = (row_ - way + 5) % 5;
            if (row_ == 4) return void((column_ = wanted / 3, kept_ = wanted));
            // The nearest key, if there is none above or below
            for (int away = 0; away < 9; away++)
                for (const int column : {wanted - away, wanted + away})
                    if (column >= 0 && column < 9 && at(row_, column).key != Key::None) return void(column_ = column);
        }
    }
    if (way > 0) {  // 0x40d80
        if (row_ == 0) {
            kept_ = column_;
            column_ = std::min(column_, 6);
        } else if (row_ == 1 && column_ == 5) column_ = std::max(kept_, 5);
        row_ = row_ ? row_ - 1 : 3;
    } else {  // 0x40e30
        if (row_ == 0 && column_ > 5) kept_ = column_, column_ = 6;
        row_ = row_ == 3 ? 0 : row_ + 1;
    }
}

bool Keyboard::point(float x, float y) {
    if (x < 0 || y < 2 * kHigh || y >= height()) return false;
    const int row = static_cast<int>(y / kHigh) - 2;
    for (int column = 0; column < columns(row); ++column) {
        const Place key = at(row, column);
        x -= key.width;
        if (x >= 0) continue;
        if (key.key == Key::None) return false;
        row_ = row;
        column_ = kept_ = column;
        if (ours() && row == 4) kept_ = column * 3 + 1;
        return true;
    }
    return false;
}

Keyboard::Act Keyboard::tap(float x, float y) {
    // Where the original's keys show the other letters: at the end of the line with the name
    if (field_ == Field::Profile && y >= kHigh && y < 2 * kHigh && x >= kWide - 90 && x < kWide) return changeLayer(), Act::None;
    return point(x, y) ? press() : Act::None;
}

Keyboard::Act Keyboard::step(const Hands& now, const Hands& before, float x, float y) {
    const auto fresh = [&](bool Hands::*key) { return now.*key && !(before.*key); };
    if (fresh(&Hands::back)) return Act::Leave;
    if (now.tap) {
        if (now.y < kFootTop) return tap(now.x - x, now.y - y);
        if (now.x < kFootLayer) return Act::Leave;
        if (now.x >= kFootSend) return send() ? Act::Done : Act::None;
        return changeLayer(), Act::None;
    }
    // The menus take the pad's X and START for another A. Here each does only what the page says
    if (fresh(&Hands::again)) return changeLayer(), Act::None;
    if (fresh(&Hands::done)) return send() ? Act::Done : Act::None;
    if (fresh(&Hands::key)) return press();
    const auto go = [&](const auto& pressed) {
        const int across = pressed(&Hands::left) - pressed(&Hands::right), up = pressed(&Hands::up) - pressed(&Hands::down);
        if (across) move(across, false);
        else if (up) move(up, true);
        return across || up;
    };
    const auto held = [&](bool Hands::*key) { return static_cast<int>(now.*key); };
    if (go([&](bool Hands::*key) { return static_cast<int>(fresh(key)); })) held_ = 0;
    else if ((held(&Hands::left) || held(&Hands::right) || held(&Hands::up) || held(&Hands::down)) && ++held_ >= kFirstRepeat && (held_ - kFirstRepeat) % kRepeat == 0) go(held);
    return Act::None;
}

void Keyboard::changeLayer() {
    layer_ = (layer_ + 1) % layers();
    c.sounds.play("interfacetypescroll");
    // Where the other letters have nothing
    while (at(row_, column_).key == Key::None) row_ ? row_-- : column_ = kept_ = 0;
}

void Keyboard::erase() {
    typed_ = -1, refused_ = false;
    if (name.empty()) return;
    size_t end = name.size() - 1;
    while (end && (name[end] & 0xc0) == 0x80) --end;
    name.resize(end);
    c.sounds.play("interfacebackup");
}

void Keyboard::insert(std::string_view text) {
    typed_ = -1, refused_ = false;
    const size_t before = name.size();
    while (!text.empty()) {
        const auto rest = text;
        const auto code = takeUtf8(text);
        const size_t was = name.size();
        name.append(rest.substr(0, rest.size() - text.size()));
        if (takes(code) && used() <= limit()) continue;
        // Never silently change a pasted password into a different one.
        name.resize(hidden() ? before : was);
        c.sounds.play("interfaceerr");
        return;
    }
}

bool Keyboard::send() {
    refused_ = !complete();
    c.sounds.play(refused_ ? "interfaceerr" : "interfacetypereturn");
    return !refused_;
}

Keyboard::Edit Keyboard::event(const SDL_Event& event) {
    if (event.type == SDL_TEXTINPUT) {
        insert(event.text.text);
        return Edit::Handled;
    }
    if (event.type != SDL_KEYDOWN) return Edit::Ignore;
    const auto& key = event.key.keysym;
    switch (key.scancode) {
        case SDL_SCANCODE_LEFT:
        case SDL_SCANCODE_RIGHT:
        case SDL_SCANCODE_UP:
        case SDL_SCANCODE_DOWN:
        case SDL_SCANCODE_ESCAPE: return Edit::Ignore;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            if (key.mod & KMOD_ALT) return Edit::Ignore;
            if (!event.key.repeat && send()) return Edit::Submit;
            break;
        case SDL_SCANCODE_BACKSPACE: erase(); break;
        case SDL_SCANCODE_V:
            if (ours() && !event.key.repeat && (key.mod & (KMOD_CTRL | KMOD_GUI))) insert(input::clipboardText());
            break;
        default: break;
    }
    // Printable keys arrive through SDL_TEXTINPUT. Do not also bind them to menu actions.
    return Edit::Handled;
}

Keyboard::Act Keyboard::press() {
    const Place key = at(row_, column_);
    switch (key.key) {
        case Key::None: break;
        case Key::Letter:
            refused_ = false;
            if (used() >= limit()) {
                c.sounds.play("interfaceerr");
                break;
            }
            name += key.letter;
            typed_ = c.steps;
            sound_ = sound_ * 0x343fd + 0x269ec3;
            c.sounds.play(kTyping[(sound_ >> 17) % 3]);
            break;
        case Key::Back: erase(); break;
        case Key::Layer: changeLayer(); break;
        case Key::Done:
            if (send()) return Act::Done;
            break;
    }
    return Act::None;
}

void Keyboard::draw(Canvas& canvas, float x, float y, std::string_view title) const {
    std::string shown = name;
    if (hidden()) {
        // The last one for a moment, so that a wrong key is seen
        const size_t open = !name.empty() && typed_ >= 0 && c.steps - typed_ < kShown;
        shown = std::string(name.size() - open, '*') + name.substr(name.size() - open);
    }
    const Canvas::Write centred{.scale = kScale, .centred = true, .maxWidth = kWide};
    canvas.text(title.empty() ? capitals(c.texts[0x53]) : std::string(title), colour::kBlack, x + kWide / 2, y, centred);
    const float field = y + kHigh;
    canvas.area(x, field, x + kWide, field + kHigh, kField);
    for (const float line : {field, field + kHigh - 1}) canvas.area(x, line, x + kWide, line + 1, colour::kBlack);
    for (const float line : {x, x + kWide - 1}) canvas.area(line, field, line + 1, field + kHigh, colour::kBlack);
    const float aside = field_ == Field::Profile ? 76 : 0;
    const Canvas::Write typed{.scale = kScale, .maxWidth = kWide - 30 - aside};
    canvas.text(shown, colour::kBlack, x + 15, field - 3, typed);
    const float cursor = x + 15 + canvas.textSize(shown, kScale)[0] * canvas.fit(shown, typed);
    for (const float up : {5.0f, -5.0f}) canvas.text("|", kChosen, cursor, field + up, {.scale = kScale});
    // A real keyboard has all letters
    if (aside > 0 && canvas.buttons.family != input::Family::Keyboard) canvas.text(std::string("{again} ") + nextLayer(), colour::kBlack, x + kWide - aside / 2 - 2, field + 3, {.scale = 0.7f, .centred = true, .small = true, .maxWidth = aside});
    for (int row = 0; row < rows(); row++) {
        float left = x;
        const float top = y + kHigh * static_cast<float>(row + 2);
        for (int column = 0; column < columns(row); column++) {
            const Place key = at(row, column);
            if (key.key != Key::None) {
                canvas.area(left + 1, top + 1, left + key.width - 1, top + kHigh - 1, row == row_ && column == column_ ? kChosen : colour::kBlack);
                const std::string word = key.key == Key::Back ? c.texts["key_back"] : key.key == Key::Done ? c.texts["key_done"] : key.key == Key::Layer ? nextLayer() : key.letter == ' ' ? c.texts["key_space"] : std::string(1, key.letter);
                canvas.text(word, kLetters, left + key.width / 2, top - 2, {.scale = kScale, .centred = true, .small = true, .maxWidth = key.width - 6});
            }
            left += key.width;
        }
    }
}

void Keyboard::drawFoot(Canvas& canvas, const std::string& send) const {
    if (canvas.touching) return drawTouchPlate(canvas, nextLayer(), 175, 414, 150), drawTouchPlate(canvas, send, 365, 414, 150);
    const auto hint = [&](const std::string& words, float middle, float most) { canvas.text(words, colour::kWhite, middle, 417, {.scale = 0.75f, .centred = true, .shadow = true, .small = true, .maxWidth = most}); };
    if (canvas.buttons.family != input::Family::Keyboard) hint(std::string("{again} ") + nextLayer(), 250, 163);
    hint("{start} " + send, 475, 214);
}

}  // namespace rerun::shell
