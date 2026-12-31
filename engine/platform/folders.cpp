#include "platform/paths.h"

#include <SDL.h>

namespace fs = std::filesystem;

namespace rerun::paths {

fs::path portableFolder() {
#ifdef _WIN32
    char* base = SDL_GetBasePath();
    if (!base) return {};
    const fs::path folder = fromUtf8(base);
    SDL_free(base);
    std::error_code ec;
    // The programs are in the package's folder bin, the player's files beside it (the base ends with a separator)
    if (fs::is_regular_file(folder / "rerun-portable.txt", ec)) return folder.parent_path().parent_path();
#endif
    return {};
}

#ifndef __APPLE__
fs::path dataFolder(bool) {
    if (auto folder = portableFolder(); !folder.empty()) return folder / "data";
    return {};
}
#endif

fs::path profiles() {
    if (auto folder = portableFolder(); !folder.empty()) return folder / "profiles";
    char* base = SDL_GetPrefPath("", "ReRun");
    const fs::path folder = fromUtf8(base ? base : ".");
    SDL_free(base);
    return folder / "profiles";
}

}  // namespace rerun::paths
