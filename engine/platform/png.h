#pragma once
// Writes RGBA8 pictures as PNG (24 bit; `alpha`: 32).
#include <cstdint>
#include <filesystem>

namespace rerun {
bool writePng(const std::filesystem::path& file, const uint8_t* rgba, int width, int height, bool alpha = false);
}
