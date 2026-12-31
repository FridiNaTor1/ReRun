#pragma once
#include <span>
#include <string>
#include <string_view>

namespace rerun {

// A single preference for the game and launcher. Empty follows the system.
std::string savedLanguage();
bool saveLanguage(std::string_view tag);
std::string chooseLanguage(std::string_view wanted, std::span<const std::string_view> available);

}  // namespace rerun
