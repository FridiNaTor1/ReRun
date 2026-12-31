#pragma once
// What the launcher itself remembers. The game's own settings are in its pages and its settings.txt.
#include <filesystem>
#include <string>

namespace rerun::launcher {

struct Settings {
    std::string language;                // empty: the system's
    bool looksForUpdates = true;
    std::string passedVersion;           // this newer one the player does not want to hear of again
    bool startsAtOnce = false;           // the game, after a moment in which any press keeps the launcher
    bool calm = false;                   // pages and boards stand still
    bool wholeScreen = false;            // on a desktop; in Game Mode and on a Deck it always fills it
    std::filesystem::path folder;        // the installed versions are in folders in it; empty: versionsFolder()'s own
    std::string plays;                   // versionId() of the one that is started; empty: the best that is there
    std::string toldTrace;               // report.h: of the last trace that the player was asked about
    std::filesystem::path lastSource;    // where the player has looked for his copy

    std::filesystem::path versionsFolder() const;
};

std::filesystem::path settingsFile();
Settings loadSettings();
bool saveSettings(const Settings& settings);

}  // namespace rerun::launcher
