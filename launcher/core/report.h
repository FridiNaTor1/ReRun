#pragma once
// What a player can send when something went wrong: the logs, the traces of faults (platform/crash.h), the recordings of the
// last matches and the settings in one ZIP archive. Nothing of the game, no profiles, and nothing that signs somebody in.
#include <filesystem>
#include <string>

#include "game.h"

namespace rerun::launcher::report {

// Into the folder "reports" beside the logs; where it is, or an empty path when it cannot be written
std::filesystem::path save(const Settings& settings);
// Which trace is the newest, by a word that is another one after the next fault; empty: there is none
std::string lastTrace();

}  // namespace rerun::launcher::report
