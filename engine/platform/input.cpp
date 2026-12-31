#include "platform/input.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include "platform/log.h"

namespace rerun::input {
namespace {

struct Device {
    SDL_GameController* controller = nullptr;
    Pad pad;
    HeldPad held;
    std::optional<size_t> seat;  // none: another one stands for the same controller
};
struct Seat {
    unsigned used = 0;  // gUses at that time
    SDL_JoystickID leads = -1;  // whose input counts, when a controller is there twice
};

std::bitset<SDL_NUM_SCANCODES> gHeld, gPressed;
Mouse gMouse;
std::vector<Pad> gPads;
std::vector<Seat> gSeats;      // beside gPads
std::vector<Device> gDevices;  // all that are open, in the order in which they came
std::optional<SDL_JoystickID> gLast;  // kKeyboard or a pad's
unsigned gUses = 0, gKeysUsed = 0;
std::optional<PadPlaces> gPlaces;
uint32_t gLookedAt = 0;  // SDL's milliseconds
int gLooks = 0;          // since the pads or Steam's file have changed
std::filesystem::file_time_type gSteamFile{};

Device* findDevice(SDL_JoystickID id) {
    for (Device& device : gDevices)
        if (device.pad.id == id) return &device;
    return nullptr;
}

void use(SDL_JoystickID id) {
    gLast = id, gUses++;
    if (id == kKeyboard) gKeysUsed = gUses;
    else if (const Device* device = findDevice(id); device && device->seat) gSeats[*device->seat].used = gUses;
}

bool rests(const Pad& pad) {
    return std::ranges::none_of(pad.button, [](bool down) { return down; }) && std::ranges::none_of(pad.axis, [](float value) { return std::abs(value) > 0.5f; });
}

// Something has changed at a pad. Of two for the same controller the one that moves first leads until it is let go, and the other's part of that is
// nothing new. So it does not matter which of the two is silent. False: this pad does not count now
bool follow(Device& device, bool rested) {
    if (!device.seat) return false;
    SDL_JoystickID& leads = gSeats[*device.seat].leads;
    if (leads != device.pad.id) {
        const Device* other = findDevice(leads);
        if (other && (!rested || rests(device.pad) || !rests(other->pad))) return false;
        leads = device.pad.id;
    }
    gPads[*device.seat] = device.pad;
    return true;
}

// Who sits where: everybody stays, and whoever is new gets the first free seat
void sitDown() {
    std::vector<HeldPad> held;
    for (const Device& device : gDevices) held.push_back(device.held);
    const auto shared = sharedSeats(held);
    std::vector<bool> taken(gSeats.size());
    std::vector<std::optional<size_t>> seats(gDevices.size());  // of the first of each controller
    for (size_t i = 0; i < gDevices.size(); i++)
        if (const auto seat = gDevices[i].seat; seat && shared[i] && !taken[*seat])
            if (auto& its = seats[*shared[i]]; !its || *seat < *its) {
                if (its) taken[*its] = false;
                its = seat, taken[*seat] = true;
            }
    for (size_t i = 0; i < gDevices.size(); i++) {
        if (shared[i] != i || seats[i]) continue;
        const auto free = static_cast<size_t>(std::ranges::find(taken, false) - taken.begin());
        if (free == taken.size()) taken.push_back(false);
        seats[i] = free, taken[free] = true;
    }
    while (!taken.empty() && !taken.back()) taken.pop_back();
    std::vector<Seat> now(taken.size());
    std::vector<Pad> pads(taken.size());
    for (size_t i = 0; i < gDevices.size(); i++) {
        Device& device = gDevices[i];
        const auto to = shared[i] ? seats[*shared[i]] : std::nullopt;
        if (to) {
            const unsigned used = device.seat ? gSeats[*device.seat].used : 0;
            const bool led = device.seat && gSeats[*device.seat].leads == device.pad.id;
            Seat& its = now[*to];
            if (its.leads < 0 || (led && used >= its.used)) its.leads = device.pad.id, pads[*to] = device.pad;
            its.used = std::max(its.used, used);
        }
        if (device.seat != to || !to) {
            const char* name = SDL_JoystickName(SDL_GameControllerGetJoystick(device.controller));
            if (!to && (device.seat || !gLooks)) log::print("input: %s is there twice and stays out", name ? name : "a gamepad");
            else if (to && shared[i] != i) log::print("input: %s is pad %zu once more", name ? name : "a gamepad", *to + 1);
        }
    }
    for (size_t i = 0; i < gDevices.size(); i++) gDevices[i].seat = shared[i] ? seats[*shared[i]] : std::nullopt;
    gSeats = std::move(now), gPads = std::move(pads);
}

Family likelyFamily(SDL_GameController* controller) {
    switch (SDL_GameControllerGetType(controller)) {
        case SDL_CONTROLLER_TYPE_PS3:
        case SDL_CONTROLLER_TYPE_PS4: return Family::PlayStation4;
        case SDL_CONTROLLER_TYPE_PS5: return Family::PlayStation5;
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return Family::Nintendo;
        default: return Family::Xbox;
    }
}

// Whose buttons the pads have. Steam's file about them may be written after its pad has come, and SDL reads it every three seconds only
void lookAtPads() {
    if (!gPlaces) gPlaces = usualPadPlaces();
    gLookedAt = SDL_GetTicks();
    std::vector<SeenPad> seen;
    for (const Device& device : gDevices) {
        SDL_GameController* const controller = device.controller;
        const char *name = SDL_JoystickName(SDL_GameControllerGetJoystick(controller)), *path = SDL_GameControllerPath(controller);
        seen.push_back({path ? path : "", name ? name : "", SDL_GameControllerGetVendor(controller), SDL_GameControllerGetProduct(controller), likelyFamily(controller)});
#if SDL_VERSION_ATLEAST(2, 30, 0)
        seen.back().steams = SDL_GameControllerGetSteamHandle(controller) != 0;
#endif
    }
    const std::vector<HeldPad> held = whatIsHeld(seen, *gPlaces);
    std::vector<bool> news(held.size());
    for (size_t i = 0; i < held.size(); i++) {
        news[i] = gDevices[i].held != held[i] || !gLooks;
        gDevices[i].held = held[i], gDevices[i].pad.family = held[i].family;
    }
    sitDown();
    for (size_t i = 0; i < held.size(); i++)
        if (news[i] && gDevices[i].seat) log::print("input: pad %zu has the buttons of %s, %s", *gDevices[i].seat + 1, std::string(wordOf(held[i].family)).c_str(), wordOf(held[i].by));
    gLooks++;
}

void lookAgain() {
    constexpr uint32_t kEvery = 500;
    constexpr int kAtFirst = 12;  // looks, after a change
    if (gDevices.empty() || SDL_GetTicks() - gLookedAt < kEvery) return;
    if (!gPlaces) gPlaces = usualPadPlaces();
    std::error_code error;
    std::filesystem::file_time_type written{};
    for (const auto& file : gPlaces->steamFiles)
        if (written = std::filesystem::last_write_time(file, error); !error) break;
    if (error) written = {};
    if (std::exchange(gSteamFile, written) != written) gLooks = std::min(gLooks, 1);
    if (gLooks < kAtFirst) lookAtPads();
    else gLookedAt = SDL_GetTicks();
}

void add(int index) {
    SDL_GameController* controller = SDL_GameControllerOpen(index);
    if (!controller) return;
    const SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller));
    if (findDevice(id)) {
        SDL_GameControllerClose(controller);
        return;
    }
    gDevices.push_back({.controller = controller});
    gDevices.back().pad.id = id;
    log::print("input: gamepad %s", SDL_JoystickName(SDL_GameControllerGetJoystick(controller)));
    gLooks = 0, lookAtPads();
}

void remove(SDL_JoystickID id) {
    const auto gone = std::ranges::find(gDevices, id, [](const Device& device) { return device.pad.id; });
    if (gone == gDevices.end()) return;
    const auto seat = gone->seat;
    SDL_GameControllerClose(gone->controller);
    gDevices.erase(gone);
    sitDown();
    if (gLast == id) {
        gLast.reset();
        if (seat && *seat < gPads.size() && gPads[*seat].id >= 0) gLast = gPads[*seat].id;  // the same controller by its other name
    }
    gLooks = std::min(gLooks, 1);
}

}  // namespace

bool open() {
    // A Nintendo pad's A is the one that says A, wherever it lies: so are the pictures
    SDL_SetHintWithPriority(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "1", SDL_HINT_OVERRIDE);
    if (!(SDL_WasInit(SDL_INIT_GAMECONTROLLER) & SDL_INIT_GAMECONTROLLER) && SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        log::print("input: no gamepads: %s", SDL_GetError());
        return false;
    }
#ifdef __ANDROID__
    // The activity may have ended and started again in the same process. SDL sends
    // no new connection event for the pads it still has from the first launch.
    const int count = SDL_NumJoysticks();
    for (int i = 0; i < count; ++i)
        if (SDL_IsGameController(i)) add(i);
#endif
    return true;
}

void close() {
    for (const Device& device : gDevices) SDL_GameControllerClose(device.controller);
    gLast.reset();
    gUses = gKeysUsed = 0;
    gDevices.clear();
    gPads.clear();
    gSeats.clear();
    gHeld.reset();
    gPressed.reset();
}

std::string clipboardText() {
    char* text = SDL_GetClipboardText();
    std::string result = text ? text : "";
    SDL_free(text);
    return result;
}

void beginFrame() {
    gPressed.reset();
    gMouse.x = gMouse.y = gMouse.wheel = 0;
    lookAgain();
}

bool handleEvent(const SDL_Event& event, bool consumed) {
    switch (event.type) {
        case SDL_KEYDOWN:
            if (event.key.repeat) break;
            if (!consumed) {
                gPressed.set(static_cast<size_t>(event.key.keysym.scancode));
                gHeld.set(static_cast<size_t>(event.key.keysym.scancode));
            }
            use(kKeyboard);
            return true;
        case SDL_KEYUP: gHeld.reset(static_cast<size_t>(event.key.keysym.scancode)); break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) gHeld.reset(), gMouse.button = {};
            break;
        case SDL_MOUSEMOTION:
            gMouse.x += static_cast<float>(event.motion.xrel);
            gMouse.y += static_cast<float>(event.motion.yrel);
            break;
        case SDL_MOUSEWHEEL: gMouse.wheel += static_cast<float>(event.wheel.y); break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (event.button.button >= gMouse.button.size()) break;
            gMouse.button[event.button.button] = event.type == SDL_MOUSEBUTTONDOWN;
            if (event.type == SDL_MOUSEBUTTONUP) break;
            use(kKeyboard);
            return true;
        case SDL_CONTROLLERDEVICEADDED: add(event.cdevice.which); break;
        case SDL_CONTROLLERDEVICEREMOVED: remove(event.cdevice.which); break;
#if SDL_VERSION_ATLEAST(2, 30, 0)
        case SDL_CONTROLLERSTEAMHANDLEUPDATED: gLooks = std::min(gLooks, 1), lookAtPads(); break;
#endif
        case SDL_CONTROLLERAXISMOTION:
            if (Device* device = findDevice(event.caxis.which); device && event.caxis.axis < device->pad.axis.size()) {
                const bool rested = rests(device->pad);
                float& value = device->pad.axis[event.caxis.axis];
                const float before = value;
                value = std::max(static_cast<float>(event.caxis.value) / 32767.0f, -1.0f);
                if (!follow(*device, rested)) break;
                if (std::abs(value) <= 0.5f || (std::abs(before) > 0.5f && std::signbit(before) == std::signbit(value))) break;
                use(device->pad.id);
                return true;
            }
            break;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
            if (Device* device = findDevice(event.cbutton.which); device && event.cbutton.button < device->pad.button.size()) {
                const bool rested = rests(device->pad);
                device->pad.button[event.cbutton.button] = event.type == SDL_CONTROLLERBUTTONDOWN;
                if (!follow(*device, rested) || event.type == SDL_CONTROLLERBUTTONUP) break;
                use(device->pad.id);
                return true;
            }
            break;
        default: break;
    }
    return false;
}

bool held(SDL_Scancode key) { return gHeld.test(static_cast<size_t>(key)); }
bool pressed(SDL_Scancode key) { return gPressed.test(static_cast<size_t>(key)); }
const Mouse& mouse() { return gMouse; }
const std::vector<Pad>& pads() { return gPads; }

int lastUsed() {
    if (gLast == kKeyboard) return kKeyboard;
    if (const Device* device = gLast ? findDevice(*gLast) : nullptr; device && device->seat) return static_cast<int>(*device->seat);
    for (size_t i = 0; i < gPads.size(); i++)
        if (gPads[i].id >= 0) return static_cast<int>(i);
    return kKeyboard;
}

bool keysAfter(size_t pad) { return pad >= gSeats.size() || gKeysUsed > gSeats[pad].used; }
void lookForPads(PadPlaces places) { gPlaces = std::move(places), gLooks = 0; }

void shake(size_t pad, uint16_t strong, uint16_t weak, uint32_t milliseconds) {
    if (pad >= gSeats.size()) return;
    if (const Device* device = findDevice(gSeats[pad].leads)) SDL_GameControllerRumble(device->controller, strong, weak, milliseconds);
}

}  // namespace rerun::input
