#include "prompts/family.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>

namespace rerun::input {
namespace {

constexpr std::string_view kWords[] = {"keyboard", "xbox", "playstation-4", "playstation-5", "nintendo", "steam-deck", "steam-controller", "steam-controller-2026"};  // as Family

}  // namespace

Family padFamily(uint16_t vendor, uint16_t product, std::string_view name, bool onDeck, Family likely) {
    constexpr uint16_t kValve = 0x28de, kSony = 0x054c, kNintendo = 0x057e, kMicrosoft = 0x045e;
    const auto one = [&](std::initializer_list<uint16_t> products) { return std::find(products.begin(), products.end(), product) != products.end(); };
    if (vendor == kValve) {
        if (one({0x11ff, 0x11fc})) return likely != Family::Xbox ? likely : onDeck ? Family::SteamDeck : Family::Xbox;
        if (product == 0x1205) return Family::SteamDeck;
        if (one({0x1101, 0x1102, 0x1105, 0x1106, 0x1142, 0x1201, 0x1202})) return Family::SteamController;
        if (one({0x1302, 0x1303, 0x1304, 0x1305})) return Family::SteamController2026;
    }
    if (vendor == kSony) return one({0x0268, 0x05c4, 0x09cc, 0x0ba0}) ? Family::PlayStation4 : Family::PlayStation5;  // the third and fourth one's
    if (vendor == kNintendo) return Family::Nintendo;
    if (vendor == kMicrosoft) return Family::Xbox;
    std::string low;
    for (const char c : name) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto has = [&](std::initializer_list<const char*> words) { return std::any_of(words.begin(), words.end(), [&](const char* word) { return low.find(word) != std::string::npos; }); };
    if (has({"steam deck", "steamdeck"})) return Family::SteamDeck;
    if (has({"steam controller (2026)", "triton"})) return Family::SteamController2026;
    if (has({"steam virtual gamepad"})) return onDeck ? Family::SteamDeck : likely;
    if (has({"steam controller"})) return onDeck ? Family::SteamDeck : Family::SteamController;
    if (has({"dualsense", "ps5"})) return Family::PlayStation5;
    if (has({"dualshock", "playstation", "ps3", "ps4"})) return Family::PlayStation4;
    if (has({"nintendo", "switch", "joy-con", "pro controller"})) return Family::Nintendo;
    return likely;
}

std::string_view wordOf(Family family) { return kWords[static_cast<size_t>(family)]; }

std::optional<Family> familyOf(std::string_view word) {
    const auto found = std::find(std::begin(kWords), std::end(kWords), word);
    if (found == std::end(kWords)) return std::nullopt;
    return static_cast<Family>(found - std::begin(kWords));
}

}  // namespace rerun::input
