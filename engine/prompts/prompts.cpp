#include "prompts/prompts.h"

#include <algorithm>
#include <utility>

namespace rerun::input {
namespace {

// Each file as a list of numbers, made by game/CMakeLists.txt
constexpr uint8_t kXbox[] = {
#include "xbox.png.inc"
};
constexpr uint8_t kPlayStation[] = {
#include "playstation.png.inc"
};
constexpr uint8_t kNintendo[] = {
#include "nintendo.png.inc"
};
constexpr uint8_t kSteamDeck[] = {
#include "steamdeck.png.inc"
};
constexpr uint8_t kSteamController[] = {
#include "steamcontroller.png.inc"
};
constexpr uint8_t kSteamController2026[] = {
#include "steamcontroller2026.png.inc"
};
constexpr uint8_t kKeyboard[] = {
#include "keyboard.png.inc"
};
constexpr uint8_t kPadXbox[] = {
#include "pad-xbox.png.inc"
};
constexpr uint8_t kPadPs4[] = {
#include "pad-ps4.png.inc"
};
constexpr uint8_t kPadPs5[] = {
#include "pad-ps5.png.inc"
};
constexpr uint8_t kPadNintendo[] = {
#include "pad-nintendo.png.inc"
};
constexpr uint8_t kPadSteamDeck[] = {
#include "pad-steamdeck.png.inc"
};
constexpr uint8_t kPadSteamController[] = {
#include "pad-steamcontroller.png.inc"
};
constexpr uint8_t kPadSteamController2026[] = {
#include "pad-steamcontroller2026.png.inc"
};
struct Sheet {
    const char* name;
    Bytes file;
    float width, height;
};
// Of the buttons, in the order of Family; then the pads
const Sheet kSheets[] = {{"prompts-keyboard", kKeyboard, 1024, 2048},  {"prompts-xbox", kXbox, 1024, 512},           {"prompts-playstation", kPlayStation, 1024, 512},
                         {"prompts-playstation", kPlayStation, 1024, 512}, {"prompts-nintendo", kNintendo, 1024, 512}, {"prompts-steamdeck", kSteamDeck, 1024, 512},
                         {"prompts-steamcontroller", kSteamController, 1024, 512}, {"prompts-steamcontroller2026", kSteamController2026, 1024, 512},
                         {"pad-xbox", kPadXbox, 402, 281}, {"pad-ps4", kPadPs4, 400, 258}, {"pad-ps5", kPadPs5, 402, 273}, {"pad-nintendo", kPadNintendo, 400, 281},
                         {"pad-steamdeck", kPadSteamDeck, 465, 229}, {"pad-steamcontroller", kPadSteamController, 401, 281}, {"pad-steamcontroller2026", kPadSteamController2026, 401, 289}};

// The pads from the front (SafeHouse's controls page): the part of Kenney's sheet that is cut out, in the sheet's own units, and there the middles of the buttons in the order of the cells
// below, without the four of the cross, whose middle comes last
struct Diagram {
    const char* sheet;
    float x, y, width, height;
    std::array<std::array<float, 2>, 15> at;
};
constexpr Diagram kPads[] = {
    {"pad-xbox", 6.875f, 14, 50.25f, 35.125f, {{{42.9f, 28.9f}, {46.9f, 24.9f}, {38.9f, 24.9f}, {42.9f, 20.9f}, {17, 16.4f}, {47, 16.4f}, {17, 12}, {47, 12}, {29.1f, 24.8f}, {34.7f, 24.8f},
        {20.4f, 23.4f}, {35.9f, 31.9f}, {20.4f, 23.4f}, {35.9f, 31.9f}, {25.5f, 32.4f}}}},
    {"pad-ps4", 7, 14.875f, 50, 32.25f, {{{46.4f, 29.4f}, {49.4f, 26.4f}, {43.4f, 26.4f}, {46.4f, 23.4f}, {17.9f, 16.4f}, {46.1f, 16.4f}, {17.9f, 12.4f}, {46.1f, 12.4f}, {23.4f, 19.5f},
        {40.6f, 19.5f}, {24, 31.9f}, {40, 31.9f}, {24, 31.9f}, {40, 31.9f}, {17.9f, 25.9f}}}},
    {"pad-ps5", 6.875f, 15, 50.25f, 34.125f, {{{46.4f, 29.4f}, {49.4f, 26.4f}, {43.4f, 26.4f}, {46.4f, 23.4f}, {17.9f, 16.5f}, {46.1f, 16.5f}, {17.9f, 12.5f}, {46.1f, 12.5f},
        {22.6f, 18.8f}, {41.4f, 18.8f}, {25, 31.9f}, {39, 31.9f}, {25, 31.9f}, {39, 31.9f}, {17.9f, 25.9f}}}},
    {"pad-nintendo", 7, 13.875f, 50, 35.125f, {{{44.9f, 27.9f}, {48.9f, 24.9f}, {40.9f, 24.9f}, {44.9f, 21.9f}, {17.5f, 16.1f}, {46.5f, 16.1f}, {17.5f, 11.7f}, {46.5f, 11.7f}, {28, 21.5f},
        {36, 21.5f}, {18.9f, 23.9f}, {37.9f, 31.9f}, {18.9f, 23.9f}, {37.9f, 31.9f}, {24.9f, 31.9f}}}},
    {"pad-steamdeck", 3, 16.5f, 58.125f, 28.625f, {{{55.2f, 28.3f}, {57.2f, 26.3f}, {53.2f, 26.3f}, {55.2f, 24.3f}, {10, 19.6f}, {54, 19.6f}, {10, 16.1f}, {54, 16.1f}, {16.1f, 22.3f},
        {47.9f, 22.3f}, {15.2f, 27.6f}, {48.8f, 27.6f}, {15.2f, 27.6f}, {48.8f, 27.6f}, {8.8f, 26.3f}}}},
    {"pad-steamcontroller", 7, 15, 50.125f, 35.125f, {{{37.4f, 35.4f}, {40.4f, 32.5f}, {34.4f, 32.5f}, {37.4f, 29.4f}, {17.5f, 16.4f}, {46.5f, 16.4f}, {17.5f, 12.4f}, {46.5f, 12.4f},
        {28.5f, 24}, {35.5f, 24}, {26.4f, 32.4f}, {44.9f, 24.9f}, {26.4f, 32.4f}, {44.9f, 24.9f}, {18.9f, 24.9f}}}},
    {"pad-steamcontroller2026", 7, 14, 50.125f, 36.125f, {{{47.2f, 28}, {50.2f, 25}, {44.2f, 25}, {47.2f, 22}, {17.5f, 16.3f}, {46.5f, 16.3f}, {17.5f, 12}, {46.5f, 12}, {28.6f, 19.8f},
        {35.4f, 19.8f}, {25.2f, 26}, {38.8f, 26}, {25.2f, 26}, {38.8f, 26}, {16, 25}}}},
};

// Cells of the pads' sheets: the lower, right, left and upper button, L1, R1, L2, R2, back, start, sticks, the same pressed, cross up, down, left, right, none
int cellOf(Source s, Family family) {
    if (s.kind == Source::Kind::Button) {
        const auto button = static_cast<SDL_GameControllerButton>(s.code);
        const bool turned = family == Family::Nintendo;  // there A is the right one, and X the upper one
        switch (button) {
            case SDL_CONTROLLER_BUTTON_A: return turned ? 1 : 0;
            case SDL_CONTROLLER_BUTTON_B: return turned ? 0 : 1;
            case SDL_CONTROLLER_BUTTON_X: return turned ? 3 : 2;
            case SDL_CONTROLLER_BUTTON_Y: return turned ? 2 : 3;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return 4;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return 5;
            case SDL_CONTROLLER_BUTTON_BACK: return 8;
            case SDL_CONTROLLER_BUTTON_START: return 9;
            case SDL_CONTROLLER_BUTTON_LEFTSTICK: return 12;
            case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return 13;
            case SDL_CONTROLLER_BUTTON_DPAD_UP: return 14;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return 15;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return 16;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return 17;
            case SDL_CONTROLLER_BUTTON_MAX: return 18;  // kCross
            default: return -1;
        }
    }
    switch (static_cast<SDL_GameControllerAxis>(s.code)) {
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: return 6;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return 7;
        case SDL_CONTROLLER_AXIS_LEFTX:
        case SDL_CONTROLLER_AXIS_LEFTY: return 10;
        case SDL_CONTROLLER_AXIS_RIGHTX:
        case SDL_CONTROLLER_AXIS_RIGHTY: return 11;
        default: return -1;
    }
}

int cellOfKey(Source s) {
    if (s.kind == Source::Kind::Mouse) {
        constexpr std::array kMouse{-1, 5, 50, 49, 53, 54};
        return static_cast<size_t>(s.code) < kMouse.size() ? kMouse[static_cast<size_t>(s.code)] : -1;
    }
    const int k = s.code;
    if (k >= SDL_SCANCODE_A && k <= SDL_SCANCODE_Z) return 13 + k - SDL_SCANCODE_A;
    if (k >= SDL_SCANCODE_1 && k <= SDL_SCANCODE_9) return 40 + k - SDL_SCANCODE_1;
    if (k >= SDL_SCANCODE_F1 && k <= SDL_SCANCODE_F12) return 57 + k - SDL_SCANCODE_F1;
    constexpr std::pair<SDL_Scancode, int> kOthers[] = {
        {SDL_SCANCODE_RETURN, 0}, {SDL_SCANCODE_ESCAPE, 1}, {SDL_SCANCODE_TAB, 2}, {SDL_SCANCODE_SPACE, 3}, {SDL_SCANCODE_BACKSPACE, 4}, {SDL_SCANCODE_UP, 6}, {SDL_SCANCODE_DOWN, 7},
        {SDL_SCANCODE_LEFT, 8}, {SDL_SCANCODE_RIGHT, 9}, {SDL_SCANCODE_LSHIFT, 10}, {SDL_SCANCODE_LCTRL, 11}, {SDL_SCANCODE_LALT, 12}, {SDL_SCANCODE_0, 39}, {SDL_SCANCODE_MINUS, 69},
        {SDL_SCANCODE_EQUALS, 70}, {SDL_SCANCODE_LEFTBRACKET, 71}, {SDL_SCANCODE_RIGHTBRACKET, 72}, {SDL_SCANCODE_SEMICOLON, 73}, {SDL_SCANCODE_APOSTROPHE, 74}, {SDL_SCANCODE_COMMA, 75},
        {SDL_SCANCODE_PERIOD, 76}, {SDL_SCANCODE_SLASH, 77}, {SDL_SCANCODE_BACKSLASH, 78}, {SDL_SCANCODE_GRAVE, 79}, {SDL_SCANCODE_INSERT, 80}, {SDL_SCANCODE_DELETE, 81},
        {SDL_SCANCODE_PAGEUP, 82}, {SDL_SCANCODE_PAGEDOWN, 83}, {SDL_SCANCODE_HOME, 84}, {SDL_SCANCODE_END, 85}, {SDL_SCANCODE_CAPSLOCK, 86}};
    const auto found = std::find_if(std::begin(kOthers), std::end(kOthers), [&](const auto& o) { return o.first == k; });
    return found == std::end(kOthers) ? -1 : found->second;
}

// Keys whose place says another letter on this keyboard, or that have a twin with the same picture, show their name
bool asPictured(SDL_Scancode k) {
    if (k > SDL_SCANCODE_0 && (k < SDL_SCANCODE_MINUS || k > SDL_SCANCODE_SLASH)) return true;
    const SDL_Keycode here = SDL_GetKeyFromScancode(k);
    constexpr std::string_view kSigns = "-=[]\\#;'`,./";  // from SDL_SCANCODE_MINUS on
    char wanted = 0;
    if (k >= SDL_SCANCODE_A && k <= SDL_SCANCODE_Z) wanted = static_cast<char>('a' + k - SDL_SCANCODE_A);
    else if (k >= SDL_SCANCODE_1 && k <= SDL_SCANCODE_9) wanted = static_cast<char>('1' + k - SDL_SCANCODE_1);
    else if (k == SDL_SCANCODE_0) wanted = '0';
    else if (k >= SDL_SCANCODE_MINUS) wanted = kSigns[static_cast<size_t>(k - SDL_SCANCODE_MINUS)];
    return !wanted || here == SDLK_UNKNOWN || here == wanted;  // unknown: no window has asked for the layout yet
}

}  // namespace

std::optional<Prompt> promptOf(Source s, Family family) {
    if (!s) return std::nullopt;
    size_t sheet = 0;
    int cell = -1;
    if (s.ofPad()) {
        if (family == Family::Keyboard) family = Family::Xbox;
        sheet = static_cast<size_t>(family), cell = cellOf(s, family);
        // The older Steam Controller has a pad in place of the second stick, whose press has no picture of its own
        if (family == Family::SteamController && cell >= 13) cell = cell == 13 ? 11 : cell - 1;
    } else {
        // The letter's picture of what the key types here
        if (s.kind == Source::Kind::Key && !asPictured(static_cast<SDL_Scancode>(s.code))) {
            const SDL_Keycode types = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(s.code));
            if (types < 'a' || types > 'z') return std::nullopt;
            s = Source::key(static_cast<SDL_Scancode>(SDL_SCANCODE_A + (types - 'a')));
        }
        cell = cellOfKey(s);
    }
    if (cell < 0) return std::nullopt;
    const Sheet& from = kSheets[sheet];
    const float x = 16 + 144 * static_cast<float>(cell % 7), y = 16 + 144 * static_cast<float>(cell / 7);
    return Prompt{from.name, {x / from.width, y / from.height, (x + 112) / from.width, (y + 112) / from.height}};
}

std::optional<PadPicture> padPictureOf(Family family) {
    if (family == Family::Keyboard) return std::nullopt;
    const Diagram& pad = kPads[static_cast<size_t>(family) - 1];
    return PadPicture{pad.sheet, pad.width / pad.height};
}

std::optional<std::array<float, 2>> placeOf(Source s, Family family) {
    if (family == Family::Keyboard || !s.ofPad()) return std::nullopt;
    const Diagram& pad = kPads[static_cast<size_t>(family) - 1];
    const int cell = cellOf(s, family);
    if (cell < 0) return std::nullopt;
    const auto& at = pad.at[std::min(static_cast<size_t>(cell), pad.at.size() - 1)];
    return std::array{(at[0] - pad.x) / pad.width, (at[1] - pad.y) / pad.height};
}

// The letters are holes in the buttons and would show whatever lies behind. Every hole that has no way to the outside becomes dark
static void fillLetters(ImageLevel& image) {
    const size_t wide = image.width, count = wide * image.height;
    const auto alpha = [&](size_t i) -> uint8_t& { return image.rgba[i * 4 + 3]; };
    std::vector<bool> outside(count);
    std::vector<size_t> open{0};  // the corner of a sheet is empty
    outside[0] = true;
    while (!open.empty()) {
        const size_t at = open.back(), x = at % wide;
        open.pop_back();
        const auto visit = [&](size_t next) {
            if (!outside[next] && alpha(next) < 128) outside[next] = true, open.push_back(next);
        };
        if (x) visit(at - 1);
        if (x + 1 < wide) visit(at + 1);
        if (at >= wide) visit(at - wide);
        if (at + wide < count) visit(at + wide);
    }
    constexpr int kDark[] = {0x24, 0x22, 0x28};
    const auto hole = [&](size_t i) { return !outside[i] && alpha(i) < 128; };
    std::vector<size_t> holes;
    for (size_t i = 0; i < count; i++) {
        const size_t x = i % wide;
        // With the soft edge about it
        if (hole(i) || (alpha(i) < 255 && ((x && hole(i - 1)) || (x + 1 < wide && hole(i + 1)) || (i >= wide && hole(i - wide)) || (i + wide < count && hole(i + wide))))) holes.push_back(i);
    }
    for (const size_t i : holes) {
        const int a = alpha(i);
        for (size_t channel = 0; channel < 3; channel++) {
            uint8_t& value = image.rgba[i * 4 + channel];
            value = static_cast<uint8_t>((value * a + kDark[channel] * (255 - a)) / 255);
        }
        alpha(i) = 255;
    }
}

Image promptSheet(const std::string& sheet) {
    const auto found = std::find_if(std::begin(kSheets), std::end(kSheets), [&](const Sheet& s) { return sheet == s.name; });
    if (found == std::end(kSheets)) throw FormatError("no such sheet of buttons: " + sheet);
    Image out = readPng(found->file);
    if (!sheet.starts_with("pad-")) fillLetters(out.levels[0]);
    addLevels(out, 3);  // for small pictures; the cells' own edge of 8 points is enough for three halvings
    return out;
}

std::string nameOf(Source s) {
    if (s.kind == Source::Kind::Key)
        if (const char* name = SDL_GetKeyName(SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(s.code))); name && *name) return name;
    std::string out = wordOf(s);
    std::replace(out.begin(), out.end(), '_', ' ');
    return out;
}

}  // namespace rerun::input
