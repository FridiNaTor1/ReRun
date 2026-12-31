#pragma once
// The installed versions of the game: which are there, which is started, and the work on them on a thread of its own.
#include <atomic>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "install.h"
#include "settings.h"

namespace rerun::launcher {

// What a version of the game brings, by names that stay: they are keys of launcher/lang too. The first is what every one has
enum class Content : uint8_t { Original, BossBash, NewWeapons };
bool has(install::Version version, Content content);

bool canPlay(install::Version version);  // else it can be installed, and has to wait for a later ReRun

struct InstalledVersion {
    install::Version version = install::Version::Unknown;
    std::filesystem::path folder;
    bool complete = false;  // else the work on it was broken off
};
std::filesystem::path folderOf(const Settings& settings, install::Version version);
std::vector<InstalledVersion> installedVersions(const Settings& settings);
// Prefer Xbox as the base. Only an Xbox base can take an extra source.
struct PlaySelection {
    InstalledVersion base;
    std::optional<InstalledVersion> later;
};
std::optional<PlaySelection> versionToPlay(const Settings& settings, const std::vector<InstalledVersion>& all);
inline std::optional<PlaySelection> versionToPlay(const Settings& settings) { return versionToPlay(settings, installedVersions(settings)); }
std::vector<std::string> gameArguments(const PlaySelection& play);  // what the game is started with

// One piece of work at a time
class Work {
public:
    enum class Kind : uint8_t { None, Identify, Install, Verify, Uninstall };
    ~Work();
    void identify(const std::filesystem::path& source, const std::filesystem::path& versionsFolder);
    void install(const std::filesystem::path& source, const std::filesystem::path& versionsFolder);  // or repair, or go on
    void verify(const std::filesystem::path& folder);
    void uninstall(const std::filesystem::path& folder);
    void cancel() { cancelled_ = true; }

    struct State {
        Kind kind = Kind::None;
        bool runs = false;
        install::Progress::Phase phase = install::Progress::Phase::Checking;
        uint64_t done = 0, total = 0;
        std::string file;
        install::Source source;  // of identify and install
        install::Result result;
        uint64_t room = 0;       // free where it goes
    };
    State state() const;

private:
    template <class F>
    void begin(Kind kind, F&& work);
    bool progress(const install::Progress& p);

    mutable std::mutex lock_;
    State state_;
    std::atomic<bool> cancelled_ = false;
    std::thread thread_;
};

}  // namespace rerun::launcher
