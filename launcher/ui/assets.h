#pragma once
// The files of launcher/assets and launcher/lang, which are part of the program.
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace rerun::ui {
std::span<const uint8_t> asset(std::string_view name);  // empty: there is none of that name
std::vector<std::string_view> assetNames();
}  // namespace rerun::ui
