#pragma once
// Looks for a newer release and puts it in place of this one. After FSWLauncher's launcher/core/update.* (same author); RELEASING.md describes the releases.
//
// The newest release (GitHub's API; drafts and trial versions never count) carries ReRun-update.json (tools/release/release_manifest.py): version, date, what is new,
// and each package's file, size and SHA-256. A package knows its kind from rerun-package.txt beside the program:
//   linux-appimage    the new file is loaded beside the old one, checked, and renamed over it.
//   windows-portable  a program that runs cannot be replaced: a copy of the new launcher waits until this one is closed, changes the files (the old ones are kept until all of
//                     it has worked, else they come back) and starts the launcher again.
//   macos-arm64       the whole app changes places with the new one.
// Settings, profiles and the installed game are in other folders and stay. After a failure the old version is still there, and the next start says why.
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "http.h"

namespace rerun::launcher::update {
namespace fs = std::filesystem;

inline constexpr const char* kApiUrl = "https://api.github.com/repos/FridiNaTor1/ReRun/releases/latest";
inline constexpr const char* kReleasesPage = "https://github.com/FridiNaTor1/ReRun/releases/latest";
inline constexpr const char* kManifestName = "ReRun-update.json";
inline constexpr const char* kPackageMarker = "rerun-package.txt";
// Test hooks: another API address (a local server), and with it a pretended version of this build (so a development
// build can be tested). The version hook is ignored without the address.
inline constexpr const char* kApiUrlEnv = "RERUN_UPDATE_URL";
inline constexpr const char* kTestVersionEnv = "RERUN_UPDATE_TEST_VERSION";

using Log = std::function<void(const std::string&)>;

// ------------------------------------------------------------ versions
// This build's version, or the test's
std::string currentVersion();
// Release builds check for updates; development builds only when a test points the check at its own server.
bool checksAllowed();
// "v0.1.42" / "0.1.42" -> {0, 1, 42}; empty when it is not a version ("0.2.0-rc1": the numbers before the suffix).
std::vector<int> versionParts(std::string version);
// <0, 0, >0 like strcmp; missing parts count as 0.
int compareVersions(const std::string& a, const std::string& b);

// ------------------------------------------------------------ releases
struct Package {
    std::string key, file, sha256, url;
    uint64_t size = 0;
};
struct Release {
    std::string tag, version, commit, date, notes, page;
    std::map<std::string, Package> packages;     // by key ("linux-appimage", "windows-portable", ...)
    std::map<std::string, std::string> updater;  // installation kind -> package key
};
// Reads a release from GitHub's API answer and the release's ReRun-update.json (no network; tests).
// Throws with a short reason.
Release parseRelease(const std::string& apiJson, const std::string& manifestJson);
// The latest release and its manifest. Throws with a short reason (offline, no manifest, ...).
Release fetchLatest(const std::atomic<bool>* cancel = nullptr);

// ------------------------------------------------------------ this installation
enum class Kind { Unsupported, AppImage, WindowsPortable, MacBundle };
const char* kindKey(Kind kind);
Kind kindFromKey(const std::string& key);
struct Install {
    Kind kind = Kind::Unsupported;
    fs::path target;   // the AppImage file or the package folder that is replaced
    fs::path staging;  // where the download goes: beside the target, on the same drive
};
Install detectInstall();
// The package a release offers for this installation, or nothing.
std::optional<Package> packageFor(const Release& release, const Install& install);

// ------------------------------------------------------------ staging and the swap
struct Plan {
    Kind kind = Kind::Unsupported;
    fs::path source;   // the new AppImage, or the unpacked package folder
    fs::path target;
    fs::path staging;
    std::string version, fromVersion;
};
void savePlan(const Plan& plan, const fs::path& file);
Plan loadPlan(const fs::path& file);  // throws when it is not a plan
// Downloads the package beside the installation, checks its size and SHA-256 against the manifest and unpacks it.
// Nothing of the installation changes. Throws with a reason (the download is removed again).
Plan stage(const Release& release, Install install, const net::Progress& progress, const std::atomic<bool>* cancel,
           const Log& log);
// The swap. Throws with a message for the player; the previous version stays in place on failure.
void apply(const Plan& plan, const Log& log, int attempts = 40);
// The launcher of the updated installation, started on its own (it outlives this process).
void startLauncher(const Plan& plan);
#ifdef _WIN32
// Windows: starts the helper (a copy of the new launcher in <staging>\helper) that waits for this process to end,
// applies the plan and (restart) starts the launcher. Throws when it cannot be started.
void launchHelper(const Plan& plan, bool restart);
#endif
// --apply-update PLAN [--wait-pid PID] [--restart] [--attempts N]: the swap as its own process (the Windows helper;
// tests). Writes the result file; returns the exit code (0 updated, 1 failed, 2 bad arguments).
int applyMain(const std::vector<std::string>& args);
// After the launcher's window closed with a staged plan: Linux and macOS apply it here, Windows hands it to the helper; the
// result is written for the next start, and (restart) the launcher starts again (the new one, or the old one after a
// failure, which then shows why). True: the helper goes on once this program has ended, so there is no result yet.
bool finish(const Plan& plan, bool restart);

// The result the next start shows ("Updated to 0.2.0" / why it failed), in the launcher's config folder.
struct Result {
    bool ok = false;
    std::string version, fromVersion;
    std::string key, detail;  // why not: a line of launcher/lang and what belongs in it, or only the detail
};
fs::path resultFile();
void writeResult(const Plan& plan, bool ok, const std::string& key = {}, const std::string& detail = {});
// The last update's result (and forgets it), or nothing.
std::optional<Result> takeResult();
// Leftovers of an earlier update (the old files, the helper, a download that was not used).
void cleanup(const Install& install);
}  // namespace rerun::launcher::update
