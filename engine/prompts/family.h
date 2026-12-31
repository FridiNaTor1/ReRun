#pragma once
// Which pad somebody holds, for the pictures of its buttons. In the launcher as in the game.
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace rerun::input {

enum class Family : uint8_t { Keyboard, Xbox, PlayStation4, PlayStation5, Nintendo, SteamDeck, SteamController, SteamController2026 };  // the keyboard has the mouse beside it
constexpr std::array kFamilies{Family::Keyboard, Family::Xbox, Family::PlayStation4, Family::PlayStation5, Family::Nintendo, Family::SteamDeck, Family::SteamController, Family::SteamController2026};

// By the numbers of its maker and kind, else by its name; what nobody knows is like an Xbox's. Steam's own pad stands for any other one: whoever knows which says so
// (`likely`, platform/real_pads.h), else it is the Deck's, or on another computer an Xbox's, which it behaves like
Family padFamily(uint16_t vendor, uint16_t product, std::string_view name, bool onDeck, Family likely = Family::Xbox);

// For files: xbox, playstation-5, ...
std::string_view wordOf(Family family);
std::optional<Family> familyOf(std::string_view word);

}  // namespace rerun::input
