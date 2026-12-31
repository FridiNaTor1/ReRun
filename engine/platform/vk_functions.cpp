#include "platform/vk_functions.h"

#include <SDL.h>

#include "platform/log.h"
#include "platform/vk_display.h"

namespace rerun {
#ifdef RERUN_VULKAN
#define RERUN_ONE(name) PFN_##name name = nullptr;
RERUN_VULKAN(RERUN_ONE)
#undef RERUN_ONE

namespace {
bool load() {
#ifdef _WIN32
    void* library = SDL_LoadObject("vulkan-1.dll");
#else
    void* library = SDL_LoadObject("libvulkan.so.1");
#endif
    if (!library) return log::print("vulkan: %s", SDL_GetError()), false;
    bool all = true;
    const auto find = [&](const char* name) {
        void* found = SDL_LoadFunction(library, name);
        if (!found) log::print("vulkan: no %s", name), all = false;
        return found;
    };
#define RERUN_ONE(name) name = reinterpret_cast<PFN_##name>(find(#name));
    RERUN_VULKAN(RERUN_ONE)
#undef RERUN_ONE
    return all;
}
}  // namespace

bool vk::there() {
    static const bool loaded = load();
    return loaded;
}
#else
bool vk::there() { return true; }
#endif
}  // namespace rerun
