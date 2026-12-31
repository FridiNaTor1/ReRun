#pragma once
// Where things are on this computer. Paths as text are UTF-8 everywhere.
#include <filesystem>
#include <string>

namespace rerun::launcher {

std::string environment(const char* name);  // empty: not set
std::string textOf(const std::filesystem::path& path);
std::string plainPath(const std::string& path);  // for a player's eyes and the Explorer: without Windows' \\?\ in front, which our long paths have
std::filesystem::path pathOf(const std::string& text);
std::string shortPath(const std::filesystem::path& path);  // for reading: ~ for the player's own folder

std::filesystem::path home();
std::filesystem::path downloads();  // wherever it is, and whatever its name
// Of the launcher, where the game keeps its profiles and settings too: ~/.local/share/ReRun, %APPDATA%\ReRun, or the folder of a portable package
std::filesystem::path userFolder();
std::filesystem::path programFolder();  // of the running program
std::filesystem::path appImage();       // the file, when this runs out of one
// What starts this launcher again, from anywhere: the AppImage, or the program itself
std::filesystem::path launcherProgram();
std::filesystem::path gameProgram();    // rerun, beside the launcher; empty: not there

bool onDeck();
bool inGameMode();  // Steam's, where one window fills the screen and nothing is behind it

// Writes beside it and renames, so that there is always a whole file; false when it cannot
bool writeWhole(const std::filesystem::path& file, const std::string& text);
std::string readText(const std::filesystem::path& file);  // empty when there is none

}  // namespace rerun::launcher
