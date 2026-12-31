#pragma once
// The game window (SDL2): windowed / borderless (desktop-size fullscreen) / exclusive fullscreen at a chosen
// resolution, on a chosen monitor, any aspect ratio (16:9, 21:9, 32:9 ...; the picture is never stretched: the display
// letter- or pillar-boxes what has a fixed aspect, later the 3D view shows more). Alt+Enter switches between the
// configured fullscreen mode and a window at run time; the size can change at any time (the display follows).
#include <SDL.h>

#include <string>
#include <vector>

namespace rerun::window {
enum class Mode { Windowed = 0, Borderless = 1, Fullscreen = 2 };
Mode modeFromString(const std::string& text, Mode fallback);
const char* modeName(Mode mode);

struct Options {
    Mode mode = Mode::Borderless;
    int width = 0, height = 0;  // 0 0: the monitor's desktop size (windowed: 1280 x 720 when 0)
    int monitor = 0;            // SDL display index (out of range: 0)
    bool hidden = false;        // created hidden (scripted runs)
    std::string title = "ReRun";
};

bool open(const Options& options);  // SDL video + a Vulkan-capable window; false with the reason logged
void close();
SDL_Window* handle();
void setMode(Mode mode);
void configure(Mode mode, int width, int height, int monitor);
struct Size {
    int width = 0, height = 0;
};
int monitors();
std::vector<Size> resolutions(int monitor);  // that it can show whole, the largest first
int refreshRate();                           // of the window's monitor, pictures a second; 0: nobody knows
Mode mode();
void toggleFullscreen();                // Alt+Enter
void drawableSize(int* width, int* height);
bool handleEvent(const SDL_Event& e);   // true: the size changed (the display must follow)
bool hasFocus();
void openLink(const std::string& address);  // in the browser, sooner or later or never
}  // namespace rerun::window
