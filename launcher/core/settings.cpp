#include "settings.h"

#include "lines.h"
#include "places.h"
#include "platform/language.h"

namespace rerun::launcher {

std::filesystem::path Settings::versionsFolder() const { return folder.empty() ? userFolder() / "game" : folder; }

std::filesystem::path settingsFile() { return userFolder() / "launcher.txt"; }

Settings loadSettings() {
    Settings out;
    const auto lines = parseLines(readText(settingsFile()));
    const auto yes = [&](const char* key, bool& value) {
        if (const std::string text = valueOf(lines, key); text == "0" || text == "1") value = text == "1";
    };
    out.language = savedLanguage();
    yes("updates", out.looksForUpdates), yes("start-at-once", out.startsAtOnce), yes("calm", out.calm), yes("whole-screen", out.wholeScreen);
    out.passedVersion = valueOf(lines, "passed-version"), out.plays = valueOf(lines, "plays");
    if (const auto folder = pathOf(valueOf(lines, "folder")); folder.is_absolute()) out.folder = folder;
    out.toldTrace = valueOf(lines, "told-trace");
    out.lastSource = pathOf(valueOf(lines, "last-source"));
    return out;
}

bool saveSettings(const Settings& s) {
    if (s.language != savedLanguage() && !saveLanguage(s.language)) return false;
    return writeWhole(settingsFile(), writeLines({{"updates", s.looksForUpdates ? "1" : "0"},
                                                  {"passed-version", s.passedVersion},
                                                  {"start-at-once", s.startsAtOnce ? "1" : "0"},
                                                  {"calm", s.calm ? "1" : "0"},
                                                  {"whole-screen", s.wholeScreen ? "1" : "0"},
                                                  {"folder", textOf(s.folder)},
                                                  {"plays", s.plays},
                                                  {"told-trace", s.toldTrace},
                                                  {"last-source", textOf(s.lastSource)}}));
}

}  // namespace rerun::launcher
