#include "browse.h"

#include <algorithm>
#include <cstdio>

#include "io/text.h"
#include "places.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace rerun::launcher {
namespace {

// Also packed files, so that somebody who has only those reads what to do with them (source_packed)
bool canHoldTheGame(const std::string& name) {
    const std::string ending = lowerText(extension(name));
    for (const char* one : {".iso", ".xiso", ".gcm", ".rvz", ".gcz", ".ciso", ".wia", ".bin", ".cue", ".img", ".dpk", ".7z", ".zip", ".rar", ".chd", ".cso"})
        if (ending == one) return true;
    return false;
}

// Windows marks what is not for the player's eyes, instead of a dot before the name
bool hiddenAway([[maybe_unused]] const fs::path& file) {
#ifdef _WIN32
    const DWORD marks = GetFileAttributesW(file.c_str());
    return marks != INVALID_FILE_ATTRIBUTES && marks & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
#else
    return false;
#endif
}

}  // namespace

std::vector<BrowseEntry> browse(const fs::path& folder, bool files, bool* readable) {
    std::vector<BrowseEntry> out;
    std::error_code error;
    fs::directory_iterator at(folder, error);
    if (readable) *readable = !error;
    for (; !error && at != fs::directory_iterator(); at.increment(error)) {
        BrowseEntry entry{at->path(), textOf(at->path().filename()), false, 0};
        std::error_code ignored;
        entry.folder = at->is_directory(ignored);
        if (entry.name.empty() || entry.name[0] == '.' || hiddenAway(entry.path) || (!entry.folder && (!files || !canHoldTheGame(entry.name)))) continue;
        if (!entry.folder) {
            entry.bytes = at->file_size(ignored);
            if (ignored) entry.bytes = 0;
        }
        out.push_back(std::move(entry));
    }
    std::sort(out.begin(), out.end(), [](const BrowseEntry& a, const BrowseEntry& b) {
        if (a.folder != b.folder) return a.folder;
        const std::string x = lowerText(a.name), y = lowerText(b.name);
        return x != y ? x < y : a.name < b.name;
    });
    return out;
}

std::vector<BrowsePlace> browsePlaces() {
    std::vector<BrowsePlace> out;
    std::error_code error;
    out.push_back({"place_home", "", home()});
    if (const fs::path at = downloads(); at != home() && fs::is_directory(at, error)) out.push_back({"place_downloads", "", at});
#ifdef _WIN32
    for (char letter = 'A'; letter <= 'Z'; letter++)
        if (const fs::path disk = std::string(1, letter) + ":\\"; fs::is_directory(disk, error)) out.push_back({"", std::string(1, letter) + ":", disk});
#elif defined(__APPLE__)
    for (const BrowseEntry& disk : browse("/Volumes", false)) out.push_back({"", disk.name, disk.path});
#else
    // Where desktops and SteamOS put disks and cards: straight there, or below the player's name
    std::vector<fs::path> seen;
    const std::string player = textOf(home().filename());
    for (const fs::path& at : {fs::path("/run/media") / player, fs::path("/run/media"), fs::path("/media") / player, fs::path("/media"), fs::path("/mnt")})
        for (const BrowseEntry& disk : browse(at, false)) {
            if (disk.name == player || std::find(seen.begin(), seen.end(), disk.path) != seen.end()) continue;
            seen.push_back(disk.path);
            out.push_back({"", disk.name, disk.path});
        }
    out.push_back({"place_computer", "", "/"});
#endif
    return out;
}

std::string sizeText(uint64_t bytes) {
    char out[32];
    if (bytes >= 1'000'000'000) std::snprintf(out, sizeof out, "%.1f GB", static_cast<double>(bytes) / 1e9);
    else std::snprintf(out, sizeof out, "%.0f MB", std::max(1.0, static_cast<double>(bytes) / 1e6));
    return out;
}

}  // namespace rerun::launcher
