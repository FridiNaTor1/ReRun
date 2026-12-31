#include "platform/window.h"

#include <SDL_vulkan.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string_view>
#include <thread>

#include "platform/log.h"

namespace rerun::window {
namespace {
SDL_Window* sWindow = nullptr;
Options sOptions;
Mode sMode = Mode::Windowed;
Mode sFullscreenMode = Mode::Borderless;  // what Alt+Enter returns to
int sWindowedW = 1280, sWindowedH = 720;

int monitorIndex() {
    const int n = SDL_GetNumVideoDisplays();
    return (sOptions.monitor >= 0 && sOptions.monitor < n) ? sOptions.monitor : 0;
}

// Windows counts a window in pixels, whatever size the player has set for everything on the screen. Elsewhere the system does that itself
float scaleOf([[maybe_unused]] int monitor) {
#ifdef _WIN32
    if (float dpi = 0; SDL_GetDisplayDPI(monitor, nullptr, &dpi, nullptr) == 0 && dpi > 96) return dpi / 96;
#endif
    return 1;
}

void applyMode(Mode m) {
    const int monitor = monitorIndex();
    if (m == Mode::Fullscreen) {
        SDL_DisplayMode want{}, got{};
        SDL_GetDesktopDisplayMode(monitor, &want);
        if (sOptions.width > 0 && sOptions.height > 0) {
            want.w = sOptions.width;
            want.h = sOptions.height;
        }
        if (SDL_GetClosestDisplayMode(monitor, &want, &got)) SDL_SetWindowDisplayMode(sWindow, &got);
        SDL_SetWindowFullscreen(sWindow, SDL_WINDOW_FULLSCREEN);
    } else if (m == Mode::Borderless) {
        SDL_SetWindowFullscreen(sWindow, SDL_WINDOW_FULLSCREEN_DESKTOP);
    } else {
        SDL_SetWindowFullscreen(sWindow, 0);
        SDL_SetWindowSize(sWindow, sWindowedW, sWindowedH);
        SDL_SetWindowPosition(sWindow, int(SDL_WINDOWPOS_CENTERED_DISPLAY(monitor)), int(SDL_WINDOWPOS_CENTERED_DISPLAY(monitor)));
    }
    sMode = m;
    int w, h;
    drawableSize(&w, &h);
    log::print("window: %s %dx%d on monitor %d", modeName(m), w, h, monitor);
}
}  // namespace

Mode modeFromString(const std::string& text, Mode fallback) {
    std::string t;
    for (char c : text) t += char(std::tolower(static_cast<unsigned char>(c)));
    if (t == "windowed") return Mode::Windowed;
    if (t == "borderless") return Mode::Borderless;
    if (t == "fullscreen") return Mode::Fullscreen;
    return fallback;
}

const char* modeName(Mode mode) {
    switch (mode) {
    case Mode::Windowed: return "windowed";
    case Mode::Borderless: return "borderless";
    case Mode::Fullscreen: return "fullscreen";
    }
    return "?";
}

bool open(const Options& options) {
    sOptions = options;
    SDL_SetHint(SDL_HINT_IME_SHOW_UI, "1");  // on Windows the words to choose from in Japanese and Korean stay unseen without it
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    if (!(SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) && SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        log::print("window: no video (%s)", SDL_GetError());
        return false;
    }
    const int monitor = monitorIndex();
    SDL_DisplayMode desktop{};
    SDL_GetDesktopDisplayMode(monitor, &desktop);
    if (options.mode == Mode::Windowed) {
        sWindowedW = options.width > 0 ? options.width : 1280;
        sWindowedH = options.height > 0 ? options.height : 720;
        if (const float scale = scaleOf(monitor); scale > 1) {
            SDL_Rect room{0, 0, desktop.w, desktop.h};
            SDL_GetDisplayUsableBounds(monitor, &room);
            const float w = static_cast<float>(sWindowedW), h = static_cast<float>(sWindowedH);
            const float by = std::max(1.0f, std::min({scale, static_cast<float>(room.w) * 0.95f / w, static_cast<float>(room.h) * 0.9f / h}));
            sWindowedW = static_cast<int>(w * by), sWindowedH = static_cast<int>(h * by);
        }
    } else {
        sWindowedW = std::max(640, desktop.w * 2 / 3);
        sWindowedH = std::max(360, desktop.h * 2 / 3);
        sFullscreenMode = options.mode;
    }
    Uint32 flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#ifdef __ANDROID__
    flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif
    if (options.hidden) flags |= SDL_WINDOW_HIDDEN;
    sWindow = SDL_CreateWindow(options.title.c_str(), int(SDL_WINDOWPOS_CENTERED_DISPLAY(monitor)),
                               int(SDL_WINDOWPOS_CENTERED_DISPLAY(monitor)), sWindowedW, sWindowedH, flags);
    if (!sWindow) {
        log::print("window: cannot create (%s)", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return false;
    }
    log::print("window: video driver %s, %d monitor(s), desktop %dx%d@%d", SDL_GetCurrentVideoDriver(),
               SDL_GetNumVideoDisplays(), desktop.w, desktop.h, desktop.refresh_rate);
    if (options.mode != Mode::Windowed) applyMode(options.mode);
    else sMode = Mode::Windowed;
    return true;
}

void close() {
    if (sWindow) SDL_DestroyWindow(sWindow);
    sWindow = nullptr;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

SDL_Window* handle() { return sWindow; }
Mode mode() { return sMode; }

void setMode(Mode m) {
    if (!sWindow) return;
    if (m != Mode::Windowed) sFullscreenMode = m;
    applyMode(m);
}

// `width` and `height` are for the whole screen; a window keeps the size that somebody has drawn it to
void configure(Mode mode, int width, int height, int monitor) {
    const bool moves = monitor != sOptions.monitor && sWindow && sMode != Mode::Windowed;
    sOptions.width = width;
    sOptions.height = height;
    sOptions.monitor = monitor;
    if (moves) {  // SDL makes a window whole on the monitor on which it stands
        SDL_SetWindowFullscreen(sWindow, 0);
        SDL_SetWindowPosition(sWindow, int(SDL_WINDOWPOS_CENTERED_DISPLAY(monitorIndex())), int(SDL_WINDOWPOS_CENTERED_DISPLAY(monitorIndex())));
    }
    setMode(mode);
}

int monitors() { return std::max(1, SDL_GetNumVideoDisplays()); }

std::vector<Size> resolutions(int monitor) {
    std::vector<Size> out;
    for (int i = 0; i < SDL_GetNumDisplayModes(monitor); i++) {
        SDL_DisplayMode mode{};
        if (SDL_GetDisplayMode(monitor, i, &mode) != 0) continue;
        if (std::none_of(out.begin(), out.end(), [&](const Size& s) { return s.width == mode.w && s.height == mode.h; })) out.push_back({mode.w, mode.h});
    }
    return out;
}

int refreshRate() {
    SDL_DisplayMode mode{};
    const int monitor = sWindow ? SDL_GetWindowDisplayIndex(sWindow) : 0;
    return SDL_GetCurrentDisplayMode(std::max(monitor, 0), &mode) == 0 ? mode.refresh_rate : 0;
}

void toggleFullscreen() { setMode(sMode == Mode::Windowed ? sFullscreenMode : Mode::Windowed); }

void drawableSize(int* width, int* height) {
    *width = *height = 0;
    if (sWindow) SDL_Vulkan_GetDrawableSize(sWindow, width, height);
}

bool handleEvent(const SDL_Event& e) {
    if (e.type == SDL_APP_DIDENTERFOREGROUND) return true;
    if (e.type != SDL_WINDOWEVENT) return false;
    if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED) {
        if (sMode == Mode::Windowed) SDL_GetWindowSize(sWindow, &sWindowedW, &sWindowedH);
        return true;
    }
    return false;
}

bool hasFocus() { return sWindow && (SDL_GetWindowFlags(sWindow) & SDL_WINDOW_INPUT_FOCUS) != 0; }

void openLink(const std::string& address) {
    // Whatever opens it is a program to be started: no picture waits for that
    std::thread([address] {
#if defined(__linux__) && !defined(__ANDROID__)
        // In Steam's Game Mode a browser has no window that anybody sees; Steam's own has
        const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
        const bool steam = std::getenv("SteamGamepadUI") || (desktop && std::string_view(desktop) == "gamescope");
        if (steam && SDL_OpenURL(("steam://openurl/" + address).c_str()) == 0) return;
#endif
        if (SDL_OpenURL(address.c_str()) != 0) log::print("window: no browser for %s (%s)", address.c_str(), SDL_GetError());
    }).detach();
}
}  // namespace rerun::window
