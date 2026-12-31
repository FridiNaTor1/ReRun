#include "platform/vk_display.h"

#include <SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#include "platform/log.h"
#include "platform/png.h"
#include "platform/vk_internal.h"

namespace rerun::vk {
namespace {
constexpr uint32_t kFrames = internal::kMaxFramesInFlight;

struct Slot {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    bool stamped = false;
};
struct State {
    SDL_Window* window = nullptr;
    bool vsync = true, swapDirty = false, drawn = false;
    bool surfaceLost = false, suspended = false, rotated = false;
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory{};
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::string name;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D extent{};
    std::vector<VkImage> images;
    std::vector<VkSemaphore> rendered;
    std::vector<VkImageView> views;  // when the picture can't be copied to the images: it is drawn there then
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImage target = VK_NULL_HANDLE;
    VkDeviceMemory targetMemory = VK_NULL_HANDLE;
    int width = 0, height = 0;
    Slot slots[kFrames];
    internal::Context context;
    internal::Hooks hooks;
    bool measured = false;
    VkQueryPool stamps = VK_NULL_HANDLE;  // two for each slot: begun, done
    double stampLength = 0;               // milliseconds
    uint64_t lastDone = 0;
    Times times;
};
State s;

bool check(VkResult r, const char* what) {
    if (r != VK_SUCCESS) log::print("vulkan: %s failed (%d)", what, int(r));
    return r == VK_SUCCESS;
}

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from, b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// The finished picture into an image that is ready to be copied to then
void show(VkCommandBuffer cmd, VkImage to, int width, int height) {
    barrier(cmd, to, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (s.hooks.show && s.hooks.show(cmd, to, width, height)) return;
    const VkClearColorValue black{};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
}

bool coded(VkFormat format) { return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_A8B8G8R8_SRGB_PACK32; }

void destroySwapchain() {
    for (VkSemaphore semaphore : s.rendered) vkDestroySemaphore(s.device, semaphore, nullptr);
    for (VkImageView view : s.views) vkDestroyImageView(s.device, view, nullptr);
    s.rendered.clear(), s.images.clear(), s.views.clear();
    if (s.swapchain) vkDestroySwapchainKHR(s.device, s.swapchain, nullptr);
    s.swapchain = VK_NULL_HANDLE;
}

// A phone may take the window away between any two Vulkan calls. Keep the device, render target and game alive.
bool windowGone(VkResult result) {
    if (result != VK_ERROR_SURFACE_LOST_KHR && result != VK_ERROR_NATIVE_WINDOW_IN_USE_KHR) return false;
    s.surfaceLost = true;
    return true;
}

void dropSurface() {
    vkDeviceWaitIdle(s.device);
    destroySwapchain();
    if (s.surface) vkDestroySurfaceKHR(s.instance, s.surface, nullptr);
    s.surface = VK_NULL_HANDLE;
    s.surfaceLost = true;
}

bool createSwapchain() {
    destroySwapchain();
    s.swapDirty = false;
    VkSurfaceCapabilitiesKHR caps;
    const VkResult query = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.physical, s.surface, &caps);
    if (windowGone(query)) return true;
    if (!check(query, "surface")) return false;
    uint32_t n = 0;
    const VkResult formatsCount = vkGetPhysicalDeviceSurfaceFormatsKHR(s.physical, s.surface, &n, nullptr);
    if (windowGone(formatsCount)) return true;
    if (!check(formatsCount, "surface formats")) return false;
    std::vector<VkSurfaceFormatKHR> formats(n);
    const VkResult formatsFound = vkGetPhysicalDeviceSurfaceFormatsKHR(s.physical, s.surface, &n, formats.data());
    if (windowGone(formatsFound)) return true;
    if (!check(formatsFound, "surface formats")) return false;
    if (formats.empty()) {
        log::print("vulkan: the surface has no format");
        return false;
    }
    // UNORM: the game's colours are display values already
    VkSurfaceFormatKHR format = formats[0];
    for (const VkSurfaceFormatKHR& f : formats)
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            format = f;
            break;
        }
    // Copying is the shortest way to the window, but only drawing works on every surface. An sRGB format needs it too, for a copy would get brighter
    VkFormatProperties can;
    vkGetPhysicalDeviceFormatProperties(s.physical, format.format, &can);
    const bool copied = caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT && can.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT && !coded(format.format);
    s.format = format.format;
    const VkResult modesCount = vkGetPhysicalDeviceSurfacePresentModesKHR(s.physical, s.surface, &n, nullptr);
    if (windowGone(modesCount)) return true;
    if (!check(modesCount, "surface modes")) return false;
    std::vector<VkPresentModeKHR> modes(n);
    const VkResult modesFound = vkGetPhysicalDeviceSurfacePresentModesKHR(s.physical, s.surface, &n, modes.data());
    if (windowGone(modesFound)) return true;
    if (!check(modesFound, "surface modes")) return false;
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!s.vsync)
        for (VkPresentModeKHR want : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
            if (std::find(modes.begin(), modes.end(), want) != modes.end()) mode = want;
    s.extent = caps.currentExtent;
    if (s.extent.width == UINT32_MAX) s.extent = {uint32_t(s.width), uint32_t(s.height)};
    s.extent.width = std::clamp(s.extent.width, caps.minImageExtent.width, caps.maxImageExtent.width);
    s.extent.height = std::clamp(s.extent.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    if (!s.extent.width || !s.extent.height) return true;  // minimised
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = s.surface;
    ci.minImageCount = caps.maxImageCount ? std::min(caps.minImageCount + 1, caps.maxImageCount) : caps.minImageCount + 1;
    ci.imageFormat = format.format, ci.imageColorSpace = format.colorSpace, ci.imageExtent = s.extent;
    ci.imageArrayLayers = 1, ci.imageUsage = copied ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    // We render in window coordinates. Let the compositor rotate landscape frames on a portrait panel.
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    // Android can report SUBOPTIMAL on every frame for this choice. Resize events still dirty the swapchain.
    s.rotated = ci.preTransform != caps.currentTransform;
    ci.compositeAlpha = caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                                                        : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = mode, ci.clipped = VK_TRUE;
    const VkResult created = vkCreateSwapchainKHR(s.device, &ci, nullptr, &s.swapchain);
    if (windowGone(created)) return true;
    if (!check(created, "swapchain")) return false;
    vkGetSwapchainImagesKHR(s.device, s.swapchain, &n, nullptr);
    s.images.resize(n), s.rendered.resize(n);
    vkGetSwapchainImagesKHR(s.device, s.swapchain, &n, s.images.data());
    const VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkSemaphore& semaphore : s.rendered) vkCreateSemaphore(s.device, &si, nullptr, &semaphore);
    if (!copied) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = s.format, vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        s.views.resize(n);
        for (uint32_t i = 0; i < n; i++) {
            vi.image = s.images[i];
            if (!check(vkCreateImageView(s.device, &vi, nullptr, &s.views[i]), "window image")) return false;
        }
    }
    log::print("vulkan: swapchain %ux%u, %u images, mode %d%s", s.extent.width, s.extent.height, n, int(mode), copied ? "" : ", drawn to");
    return true;
}

void destroyTarget() {
    if (s.target) vkDestroyImage(s.device, s.target, nullptr);
    if (s.targetMemory) vkFreeMemory(s.device, s.targetMemory, nullptr);
    s.target = VK_NULL_HANDLE, s.targetMemory = VK_NULL_HANDLE;
}

// Only a screenshot needs it
bool createTarget() {
    if (s.target) return true;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D, ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {uint32_t(s.width), uint32_t(s.height), 1};
    ii.mipLevels = ii.arrayLayers = 1, ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!check(vkCreateImage(s.device, &ii, nullptr, &s.target), "target")) return false;
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(s.device, s.target, &need);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = need.size, ai.memoryTypeIndex = internal::memoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (!check(vkAllocateMemory(s.device, &ai, nullptr, &s.targetMemory), "target memory")) return false;
    vkBindImageMemory(s.device, s.target, s.targetMemory, 0);
    return true;
}

bool createDevice() {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(s.instance, &n, nullptr);
    std::vector<VkPhysicalDevice> devices(n);
    vkEnumeratePhysicalDevices(s.instance, &n, devices.data());
    int best = -1;
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(d, &p);
        const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
                          : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                          : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU            ? 0
                                                                                   : 1;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, families.data());
        for (uint32_t q = 0; q < n && score > best; ++q) {
            VkBool32 shows = VK_TRUE;
            if (s.surface) vkGetPhysicalDeviceSurfaceSupportKHR(d, q, s.surface, &shows);
            if (!(families[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !shows) continue;
            best = score, s.physical = d, s.context.queueFamily = q, s.name = p.deviceName;
        }
    }
    if (!s.physical) {
        log::print("vulkan: no usable device");
        return false;
    }
    vkGetPhysicalDeviceMemoryProperties(s.physical, &s.memory);
    vkEnumerateDeviceExtensionProperties(s.physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> known(n);
    vkEnumerateDeviceExtensionProperties(s.physical, nullptr, &n, known.data());
    std::vector<const char*> extensions;
    if (s.surface) extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    for (const VkExtensionProperties& e : known)
        if (!std::strcmp(e.extensionName, "VK_KHR_portability_subset")) {
            extensions.push_back("VK_KHR_portability_subset");
            s.context.fans = false;  // MoltenVK
        }
    VkPhysicalDeviceFeatures has{}, want{};
    vkGetPhysicalDeviceFeatures(s.physical, &has);
    want.textureCompressionBC = has.textureCompressionBC;
    want.samplerAnisotropy = has.samplerAnisotropy;
    want.sampleRateShading = has.sampleRateShading;
    want.fillModeNonSolid = has.fillModeNonSolid;
    const float priority = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = s.context.queueFamily, qi.queueCount = 1, qi.pQueuePriorities = &priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1, di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = uint32_t(extensions.size()), di.ppEnabledExtensionNames = extensions.data();
    di.pEnabledFeatures = &want;
    if (!check(vkCreateDevice(s.physical, &di, nullptr, &s.device), "device")) return false;
    vkGetDeviceQueue(s.device, s.context.queueFamily, 0, &s.queue);
    s.context.physical = s.physical, s.context.device = s.device;
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(s.physical, &properties);
    if (properties.limits.timestampComputeAndGraphics) {
        s.stampLength = double(properties.limits.timestampPeriod) * 1e-6;
        VkQueryPoolCreateInfo ti{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        ti.queryType = VK_QUERY_TYPE_TIMESTAMP, ti.queryCount = 2 * kFrames;
        if (!check(vkCreateQueryPool(s.device, &ti, nullptr, &s.stamps), "time stamps")) s.stamps = VK_NULL_HANDLE;
    }
    for (Slot& slot : s.slots) {
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = s.context.queueFamily;
        vkCreateCommandPool(s.device, &pi, nullptr, &slot.pool);
        VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool = slot.pool, ci.commandBufferCount = 1;
        vkAllocateCommandBuffers(s.device, &ci, &slot.cmd);
        const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
        vkCreateFence(s.device, &fi, nullptr, &slot.fence);
        const VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        vkCreateSemaphore(s.device, &si, nullptr, &slot.acquired);
    }
    log::print("vulkan: %s", s.name.c_str());
    return true;
}
}  // namespace

namespace internal {
const Context* context() { return s.device ? &s.context : nullptr; }
uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < s.memory.memoryTypeCount; ++i)
        if (bits >> i & 1 && (s.memory.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}
void setHooks(const Hooks& hooks) { s.hooks = hooks; }
}  // namespace internal

bool init(const Options& options) {
    if (!there()) return false;
    s = {};
    s.window = options.window, s.vsync = options.vsync;
    s.width = std::max(options.width, 1), s.height = std::max(options.height, 1);
    std::vector<const char*> extensions;
    if (s.window) {
        unsigned n = 0;
        SDL_Vulkan_GetInstanceExtensions(s.window, &n, nullptr);
        extensions.resize(n);
        SDL_Vulkan_GetInstanceExtensions(s.window, &n, extensions.data());
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "ReRun", app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo = &app;
#ifdef __APPLE__
    extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    ii.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
    ii.enabledExtensionCount = uint32_t(extensions.size()), ii.ppEnabledExtensionNames = extensions.data();
    if (!check(vkCreateInstance(&ii, nullptr, &s.instance), "instance")) return false;
    if (s.window && !SDL_Vulkan_CreateSurface(s.window, s.instance, &s.surface)) {
        log::print("vulkan: no surface (%s)", SDL_GetError());
        return false;
    }
    if (!createDevice()) return false;
    if (s.window) {
        int w = 0, h = 0;
        SDL_Vulkan_GetDrawableSize(s.window, &w, &h);
        if (w > 0 && h > 0) s.width = w, s.height = h;
        if (!createSwapchain()) return false;
    }
    return true;
}

void shutdown() {
    if (s.device) {
        vkDeviceWaitIdle(s.device);
        if (s.hooks.release) s.hooks.release(true);
        destroyTarget();
        destroySwapchain();
        for (Slot& slot : s.slots) {
            vkDestroyCommandPool(s.device, slot.pool, nullptr);
            vkDestroyFence(s.device, slot.fence, nullptr);
            vkDestroySemaphore(s.device, slot.acquired, nullptr);
        }
        if (s.stamps) vkDestroyQueryPool(s.device, s.stamps, nullptr);
        vkDestroyDevice(s.device, nullptr);
    }
    if (s.surface) vkDestroySurfaceKHR(s.instance, s.surface, nullptr);
    if (s.instance) vkDestroyInstance(s.instance, nullptr);
    s = {};
}

const std::string& deviceName() { return s.name; }
void suspend(bool away) {
    if (!s.window || !s.device) return;
    s.suspended = away;
    dropSurface();
}

void setVsync(bool enabled) { s.swapDirty |= s.vsync != enabled, s.vsync = enabled; }
bool showing() { return s.swapchain != VK_NULL_HANDLE; }
void targetSize(int* width, int* height) { *width = s.width, *height = s.height; }

void resize(int width, int height) {
    if (width <= 0 || height <= 0 || !s.device) return;
    s.swapDirty = true;
    if (width == s.width && height == s.height) return;
    vkDeviceWaitIdle(s.device);
    destroyTarget();
    s.width = width, s.height = height;
    s.drawn = false;
}

void measure(bool enabled) { s.measured = enabled, s.times = {}, s.lastDone = 0; }
const Times& times() { return s.times; }

bool frame() {
    if (!s.device) return false;
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); };
    const Clock::time_point start = Clock::now();
    if (s.surfaceLost && !s.suspended) {
        if (s.surface) dropSurface();
        s.surfaceLost = !SDL_Vulkan_CreateSurface(s.window, s.instance, &s.surface);
    }
    if (!s.surfaceLost && s.surface && (s.swapDirty || !s.swapchain)) {
        vkDeviceWaitIdle(s.device);
        if (!createSwapchain()) return false;
    }
    Slot& slot = s.slots[s.context.slot];
    vkWaitForFences(s.device, 1, &slot.fence, VK_TRUE, UINT64_MAX);
    uint32_t image = 0;
    bool shows = s.swapchain != VK_NULL_HANDLE;
    if (shows) {
        const VkResult r = vkAcquireNextImageKHR(s.device, s.swapchain, UINT64_MAX, slot.acquired, VK_NULL_HANDLE, &image);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || windowGone(r)) shows = false;
        else if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return check(r, "next image");
        if (r != VK_SUCCESS && (r != VK_SUBOPTIMAL_KHR || !s.rotated)) s.swapDirty = true;
    }
    vkResetFences(s.device, 1, &slot.fence);
    s.times.wait = since(start);
    const Clock::time_point begun = Clock::now();
    const uint32_t stamp = 2 * uint32_t(&slot - s.slots);
    if (slot.stamped) {
        uint64_t at[2]{};
        slot.stamped = false;
        if (vkGetQueryPoolResults(s.device, s.stamps, stamp, 2, sizeof at, at, sizeof at[0], VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            // A frame's commands may be begun while the one before is still drawn: that time is the other's
            s.times.graphics = double(at[1] - std::max(at[0], std::min(s.lastDone, at[1]))) * s.stampLength;
            s.lastDone = at[1];
        }
    }
    vkResetCommandPool(s.device, slot.pool, 0);
    const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(slot.cmd, &bi);
    if (s.measured && s.stamps) {
        vkCmdResetQueryPool(slot.cmd, s.stamps, stamp, 2);
        vkCmdWriteTimestamp(slot.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s.stamps, stamp);
        slot.stamped = true;
    }
    if (s.hooks.prepare) s.hooks.prepare(slot.cmd);
    if (s.hooks.draw) s.hooks.draw(slot.cmd);
    if (shows) {
        VkImageLayout now = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        if (s.views.empty()) show(slot.cmd, s.images[image], int(s.extent.width), int(s.extent.height));
        else {
            now = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            barrier(slot.cmd, s.images[image], VK_IMAGE_LAYOUT_UNDEFINED, now);
            if (s.hooks.paint) s.hooks.paint(slot.cmd, s.views[image], s.format, int(s.extent.width), int(s.extent.height), coded(s.format));
        }
        barrier(slot.cmd, s.images[image], now, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    if (slot.stamped) vkCmdWriteTimestamp(slot.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.stamps, stamp + 1);
    vkEndCommandBuffer(slot.cmd);
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1, si.pCommandBuffers = &slot.cmd;
    if (shows) {
        si.waitSemaphoreCount = si.signalSemaphoreCount = 1;
        si.pWaitSemaphores = &slot.acquired, si.pWaitDstStageMask = &stage, si.pSignalSemaphores = &s.rendered[image];
    }
    if (!check(vkQueueSubmit(s.queue, 1, &si, slot.fence), "submit")) return false;
    s.times.commands = since(begun);
    if (shows) {
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1, pi.pWaitSemaphores = &s.rendered[image];
        pi.swapchainCount = 1, pi.pSwapchains = &s.swapchain, pi.pImageIndices = &image;
        const VkResult r = vkQueuePresentKHR(s.queue, &pi);
        if (r == VK_SUBOPTIMAL_KHR) s.swapDirty |= !s.rotated;
        else if (r == VK_ERROR_OUT_OF_DATE_KHR || windowGone(r)) s.swapDirty = true;
        else if (!check(r, "present")) return false;
    }
    s.drawn = true;
    s.context.slot = (s.context.slot + 1) % kFrames;
    return true;
}

bool copyPicture(std::vector<uint8_t>& rgba, int* width, int* height) {
    if (!s.device || !s.drawn) return false;
    vkDeviceWaitIdle(s.device);
    if (!createTarget()) { destroyTarget(); return false; }
    const VkDeviceSize bytes = VkDeviceSize(s.width) * VkDeviceSize(s.height) * 4;
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = bytes, ci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    if (!check(vkCreateBuffer(s.device, &ci, nullptr, &buffer), "read-back buffer")) return false;
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(s.device, buffer, &need);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = need.size;
    ai.memoryTypeIndex = internal::memoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    bool ok = check(vkAllocateMemory(s.device, &ai, nullptr, &memory), "read-back memory");
    if (ok) {
        vkBindBufferMemory(s.device, buffer, memory, 0);
        Slot& slot = s.slots[s.context.slot];  // idle
        vkResetCommandPool(s.device, slot.pool, 0);
        const VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        vkBeginCommandBuffer(slot.cmd, &bi);
        show(slot.cmd, s.target, s.width, s.height);
        barrier(slot.cmd, s.target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy c{};
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageExtent = {uint32_t(s.width), uint32_t(s.height), 1};
        vkCmdCopyImageToBuffer(slot.cmd, s.target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &c);
        vkEndCommandBuffer(slot.cmd);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1, si.pCommandBuffers = &slot.cmd;
        ok = check(vkQueueSubmit(s.queue, 1, &si, VK_NULL_HANDLE), "read-back");
        vkQueueWaitIdle(s.queue);
        void* data = nullptr;
        if (ok && check(vkMapMemory(s.device, memory, 0, VK_WHOLE_SIZE, 0, &data), "map")) {
            rgba.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + bytes);
            vkUnmapMemory(s.device, memory);
        }
    }
    vkDestroyBuffer(s.device, buffer, nullptr);
    if (memory) vkFreeMemory(s.device, memory, nullptr);
    *width = s.width, *height = s.height;
    return ok;
}

bool screenshot(const std::filesystem::path& file) {
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    return copyPicture(rgba, &w, &h) && writePng(file, rgba.data(), w, h);
}
}  // namespace rerun::vk
