#pragma once
// The Vulkan display: instance, device, swapchain and the frame loop. Each frame is drawn into an off-screen target the
// size of the window (or of `width` x `height` without one), then copied to the swapchain image and shown.
#include <SDL.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rerun::vk {
struct Options {
    SDL_Window* window = nullptr;  // null: no surface, no swapchain; pictures can still be read back
    int width = 1280, height = 720;
    bool vsync = true;
};
bool there();  // the system has Vulkan at all; what is wrong with it otherwise, init() finds out
bool init(const Options& options);  // false: no device, the reason is in the log
void shutdown();
const std::string& deviceName();
void suspend(bool away);  // release the surface on backgrounding and request a new one on return
void setVsync(bool enabled);
void resize(int width, int height);  // the window's drawable size changed
bool showing();  // false: the window is minimised or taken away, and nothing keeps frame() to the display's rate
void targetSize(int* width, int* height);
// What a frame cost, in milliseconds, while measured
struct Times {
    double wait = 0;       // for the graphics processor, before anything of this frame could begin
    double commands = 0;   // to write and hand over its commands
    double graphics = -1;  // on the graphics processor, of the last frame known to be done; -1: not known
};
void measure(bool enabled);
const Times& times();
bool frame();  // renders and shows one frame; false: the device was lost
// The last rendered frame.
bool copyPicture(std::vector<uint8_t>& rgba, int* width, int* height);
bool screenshot(const std::filesystem::path& file);  // PNG
}  // namespace rerun::vk
