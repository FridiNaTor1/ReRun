#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace rerun {

// The whole file; throws FormatError when it cannot be read
std::vector<uint8_t> readFile(const std::filesystem::path& path);
// Its first bytes, or all when it has fewer
std::vector<uint8_t> readStart(const std::filesystem::path& path, size_t size);
bool writeFile(const std::filesystem::path& path, const void* data, size_t size);

// A file or folder below a folder by its name on the disc, whatever its capitals; empty when it is not there
std::filesystem::path findOnDisc(const std::filesystem::path& root, std::string_view name);

// Where a file of an archive goes below a folder: rtd\texture\x.dds. Throws FormatError for a name that would lead out of it
std::filesystem::path insidePath(const std::filesystem::path& folder, std::string_view name);

// Every file below a folder, in a fixed order
std::vector<std::filesystem::path> listFiles(const std::filesystem::path& root);

}  // namespace rerun
