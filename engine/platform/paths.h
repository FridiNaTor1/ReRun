#pragma once
#include <cstdio>
#include <filesystem>
#include <string_view>

namespace rerun::paths {
// SDL passes the command line in UTF-8. On Windows also allow files beyond MAX_PATH.
std::filesystem::path fromUtf8(std::string_view text);
std::FILE* openTextOutput(const std::filesystem::path& file);
// An empty path means the program was not installed as a portable package.
std::filesystem::path portableFolder();
// The portable package has a data folder. The Mac app can also ask for an unpacked disc.
std::filesystem::path dataFolder(bool hidden);
std::filesystem::path profiles();
}  // namespace rerun::paths
