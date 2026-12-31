#pragma once
// Access to the display's Vulkan device for the renderer behind render/gpu.h (vk_gpu.cpp). Not for game code.
#include <cstdint>

#include "platform/vk_functions.h"

namespace rerun::vk::internal {
// Frames in flight: the CPU records frame N + 1 while the GPU still draws frame N. Everything the CPU writes for a frame
// exists once per slot.
constexpr uint32_t kMaxFramesInFlight = 2;

struct Context {
    uint32_t slot = 0;  // the frame slot being recorded; its previous use has finished
    uint32_t queueFamily = 0;
    bool fans = true;   // the driver has triangle fans (Metal, below MoltenVK, has none)
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
};
const Context* context();  // null when there is no device
uint32_t memoryType(uint32_t typeBits, VkMemoryPropertyFlags want);

// Called by frame(): `prepare` first in the frame's command buffer, then `draw`. `show` copies the finished picture into an
// image in TRANSFER_DST_OPTIMAL, for the window or a screenshot, false when there is none. `paint` draws it into a window's image in
// COLOR_ATTACHMENT_OPTIMAL that can't be copied to; `coded`: its format makes display values of light. `release` before the device goes away.
struct Hooks {
    void (*prepare)(VkCommandBuffer cmd) = nullptr;
    void (*draw)(VkCommandBuffer cmd) = nullptr;
    bool (*show)(VkCommandBuffer cmd, VkImage to, int width, int height) = nullptr;
    void (*paint)(VkCommandBuffer cmd, VkImageView to, VkFormat format, int width, int height, bool coded) = nullptr;
    void (*release)(bool deviceGoing) = nullptr;
};
void setHooks(const Hooks& hooks);
}  // namespace rerun::vk::internal
