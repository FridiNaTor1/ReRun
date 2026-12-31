#pragma once
// Folders and files for the launcher's own chooser, which a pad can use.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rerun::launcher {

struct BrowseEntry {
    std::filesystem::path path;
    std::string name;
    bool folder = false;
    uint64_t bytes = 0;
};
// Folders first, by name without regard to capitals; of the files those that can hold the game. Hidden ones are left out. `readable`: false when nobody may look into it
std::vector<BrowseEntry> browse(const std::filesystem::path& folder, bool files, bool* readable = nullptr);

struct BrowsePlace {
    std::string key;  // of launcher/lang; empty: `name` is a disk's
    std::string name;
    std::filesystem::path path;
};
std::vector<BrowsePlace> browsePlaces();  // home, downloads, disks and cards

std::string sizeText(uint64_t bytes);  // 433 MB, 1.2 GB

}  // namespace rerun::launcher
