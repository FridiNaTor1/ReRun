#include "report.h"

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#elif defined(__ANDROID__)
#include <sys/system_properties.h>
#else
#include <sys/utsname.h>
#endif

#include "io/file.h"
#include "io/text.h"
#include "match/replay_file.h"
#include "places.h"
#include "platform/log.h"
#include "version.h"
#include "zip.h"

namespace fs = std::filesystem;

namespace rerun::launcher::report {
namespace {
constexpr size_t kRecordings = 10;
constexpr uintmax_t kLargest = 16 * 1024 * 1024;  // of one file

std::string system() {
    std::string out = SDL_GetPlatform();
#ifdef _WIN32
    using Ask = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof version;
    if (const auto ask = reinterpret_cast<Ask>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))); ask && ask(&version) == 0)
        out += " " + std::to_string(version.dwMajorVersion) + "." + std::to_string(version.dwMinorVersion) + "." + std::to_string(version.dwBuildNumber);
#elif defined(__ANDROID__)
    for (const char* name : {"ro.build.version.release", "ro.product.manufacturer", "ro.product.model"}) {
        char value[PROP_VALUE_MAX] = "";
        if (__system_property_get(name, value) > 0) out += std::string(" ") + value;
    }
#else
    if (utsname name; uname(&name) == 0) out += std::string(" ") + name.release + " " + name.machine;
    const std::string about = readText("/etc/os-release");
    if (const size_t at = about.find("PRETTY_NAME=\""); at != std::string::npos) out += ", " + about.substr(at + 13, about.find('"', at + 13) - at - 13);
#endif
    if (onDeck()) out += ", Steam Deck";
    return out;
}

// The player's own folder has a name in it, often the player's. The place of a stick or a second disk may have it too: /run/media/name/
std::string withoutName(std::string text) {
    const auto without = [&](const std::string& what, const std::string& with) {
        for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; at += with.size()) text.replace(at, what.size(), with);
    };
    std::string start = plainPath(textOf(home()));
    const std::string name = textOf(home().filename());
    if (start.size() < 4 || name.empty()) return text;
    without(start, "~");
    std::replace(start.begin(), start.end(), '\\', '/');
    without(start, "~");
    for (const char* edge : {"/", "\\"}) without(edge + name + edge, std::string(edge) + "~" + edge);
    return text;
}

// No line that the programs write has a key, a token or a password in it. Should one ever: a long row of hexadecimal digits, and what
// stands behind the question mark of an address, stay here
std::string withoutKeys(std::string text) {
    constexpr size_t kLong = 32;
    const auto digit = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); };
    for (size_t at = 0; at < text.size(); at++) {
        size_t end = at;
        while (end < text.size() && digit(text[end])) end++;
        if (end - at >= kLong) text.replace(at, end - at, "(key)"), at += 4;
        else if (end > at) at = end - 1;
    }
    for (size_t at = 0; (at = text.find("://", at)) != std::string::npos; at += 3) {
        const size_t end = std::min(text.find_first_of(" \t\r\n\"'<>)", at), text.size()), asks = text.find('?', at);
        if (asks < end) text.replace(asks + 1, end - asks - 1, "...");
    }
    return text;
}
}  // namespace

fs::path save(const Settings& settings) {
    const fs::path folder = userFolder();
    std::vector<std::pair<std::string, std::string>> files;
    std::string about = std::string("ReRun ") + kVersion + " " + kCommit + " " + kBuildDate + "\n" + system() + "\n" + std::to_string(SDL_GetCPUCount()) + " processors, " + std::to_string(SDL_GetSystemRAM()) + " MB\n";
    for (const auto& one : installedVersions(settings)) about += "installed: " + std::string(install::versionId(one.version)) + (one.complete ? "\n" : ", not completely\n");
    if (const auto plays = versionToPlay(settings)) about += "plays: " + std::string(install::versionId(plays->base.version)) + (plays->later ? " with " + std::string(install::versionId(plays->later->version)) : "") + "\n";
    files.emplace_back("about.txt", std::move(about));

    std::error_code error;
    const auto add = [&](const fs::path& file, const std::string& name, bool words) {
        const auto size = fs::file_size(file, error);
        if (error || size > kLargest) return;
        std::string text = readText(file);
        files.emplace_back(name, words ? withoutKeys(withoutName(std::move(text))) : std::move(text));
    };
    for (const char* program : {"game", "launcher"}) {
        add(folder / (std::string(program) + "-crash.txt"), std::string(program) + "-crash.txt", true);
        const fs::path log = folder / (std::string(program) + ".log");
        add(log, textOf(log.filename()), true);
        for (int runs = 1; runs <= log::kOlder; runs++) add(log::older(log, runs), textOf(log::older(log, runs).filename()), true);
    }
    add(settingsFile(), "launcher.txt", true);
    add(folder / "profiles" / "settings.txt", "settings.txt", true);

    std::vector<std::pair<fs::file_time_type, fs::path>> matches;
    for (fs::directory_iterator each(folder / "profiles" / "matches", error), end; !error && each != end; each.increment(error))
        if (std::error_code bad; each->is_regular_file(bad)) matches.emplace_back(each->last_write_time(bad), each->path());
    std::sort(matches.rbegin(), matches.rend());
    // The players' names are the players' business. What cannot be read could have some, so it stays here
    for (size_t i = 0, packed = 0; i < matches.size() && packed < kRecordings; i++) try {
        if (fs::file_size(matches[i].second, error) > kLargest || error) continue;
        const auto match = match::withoutNames(readFile(matches[i].second));
        files.emplace_back("matches/" + textOf(matches[i].second.filename()), std::string(match.begin(), match.end()));
        packed++;
    } catch (const FormatError&) {
    }

    char name[64] = "ReRun-report.zip";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* t = std::localtime(&now)) std::strftime(name, sizeof name, "ReRun-report-%Y-%m-%d-%H%M%S.zip", t);
    const fs::path out = folder / "reports" / name;
    if (!zip::pack(out, files)) return {};
#ifdef __ANDROID__  // nobody could clear them away there; the last ones may still be on their way
    std::vector<fs::path> reports;
    for (fs::directory_iterator each(out.parent_path(), error), end; !error && each != end; each.increment(error)) reports.push_back(each->path());
    std::sort(reports.rbegin(), reports.rend());
    for (size_t i = 3; i < reports.size(); i++) fs::remove(reports[i], error);
#endif
    return out;
}

std::string lastTrace() {
    std::string out;
    for (const char* name : {"game-crash.txt", "launcher-crash.txt"}) {
        std::error_code error;
        const auto size = fs::file_size(userFolder() / name, error);
        if (error || !size) continue;
        const auto time = fs::last_write_time(userFolder() / name, error);
        out += (out.empty() ? "" : "-") + std::to_string(static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count()));
    }
    return out;
}

}  // namespace rerun::launcher::report
