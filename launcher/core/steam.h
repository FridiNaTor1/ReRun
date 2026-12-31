#pragma once
// "Add to Steam": ReRun as a game from outside of Steam, in shortcuts.vdf (binary KeyValues) of every account on this computer, with our pictures. After SafeHouse's
// launcher/steam.h (same author). While Steam runs nothing is written: it holds the list itself and would write its own over ours. Every other entry goes back byte
// for byte, a file that cannot be read whole is left alone, and the old file is kept beside it.
// RERUN_STEAM_ROOT (tests) is looked in instead of Steam's own places.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace rerun::launcher::steam {

struct Installation {
    std::filesystem::path root;
    std::vector<std::filesystem::path> accounts;  // userdata/<number>
    bool flatpak = false;
};
std::optional<Installation> find();
bool running(const Installation& steam);

struct Pictures {  // PNG
    std::span<const uint8_t> grid, wide, hero, logo, icon;
};
bool added(const Installation& steam, const std::filesystem::path& program);
// Throws Failure: steam_running, steam_bad_file, steam_cannot_write
void add(const Installation& steam, const std::filesystem::path& program, const Pictures& pictures);

}  // namespace rerun::launcher::steam
