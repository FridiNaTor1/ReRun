#pragma once
// ReRun in the desktop's list of programs, in the player's own folders: on Linux a .desktop file and its icon, on Windows a shortcut in the start menu.
// A Mac has the folder of programs for that.
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>

namespace rerun::launcher::desktop {

bool possible();
std::filesystem::path entryFile();
bool added(const std::filesystem::path& program);
// `icons`: PNG by their size; Windows takes the program's own. Throws Failure: desktop_cannot_write
void add(const std::filesystem::path& program, const std::map<int, std::span<const uint8_t>>& icons);
void remove();

}  // namespace rerun::launcher::desktop
