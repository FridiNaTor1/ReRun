#include "game.h"

#include <algorithm>

#include "places.h"

namespace fs = std::filesystem;

namespace rerun::launcher {

using install::Version;

bool has(Version version, Content content) {
    switch (version) {
        case Version::Unknown: return false;
        case Version::XboxUsa:
        case Version::XboxEur:
        case Version::CubeUsa:
        case Version::CubeEur: return content == Content::Original;
        case Version::Ps3Usa:
        case Version::Ps3Eur:
        case Version::Ps2Eur: return true;
    }
    return false;
}

bool canPlay(Version version) { return has(version, Content::Original); }

fs::path folderOf(const Settings& settings, Version version) { return settings.versionsFolder() / install::versionId(version); }

std::vector<InstalledVersion> installedVersions(const Settings& settings) {
    std::vector<InstalledVersion> out;
    for (const Version version : install::versions()) {
        const fs::path folder = folderOf(settings, version);
        if (const install::Installed found = install::installed(folder); found.version == version) out.push_back({version, folder, found.complete && install::allThere(folder)});
    }
    return out;
}

std::optional<PlaySelection> versionToPlay(const Settings& settings, const std::vector<InstalledVersion>& all) {
    const InstalledVersion *chosen = nullptr, *xbox = nullptr, *later = nullptr;
    for (const InstalledVersion& one : all) {
        if (!one.complete || !canPlay(one.version)) continue;
        if (install::versionId(one.version) == settings.plays) chosen = &one;
        if (!has(one.version, Content::NewWeapons)) {
            if (!xbox) xbox = &one;
        } else if (!later || later->version == Version::Ps2Eur) later = &one;
    }
    if (!chosen) chosen = xbox ? xbox : later;
    if (!chosen) return std::nullopt;
    PlaySelection play{*chosen};
    if (later && !has(chosen->version, Content::NewWeapons)) play.later = *later;
    return play;
}

std::vector<std::string> gameArguments(const PlaySelection& play) {
    std::vector<std::string> args{"--data", textOf(play.base.folder)};
    if (play.later) args.insert(args.end(), {"--later", textOf(play.later->folder)});
    args.push_back("--online");
    return args;
}

// ---------------------------------------------------------------- the work

Work::~Work() {
    cancel();
    if (thread_.joinable()) thread_.join();
}

Work::State Work::state() const {
    const std::lock_guard hold(lock_);
    return state_;
}

bool Work::progress(const install::Progress& p) {
    const std::lock_guard hold(lock_);
    state_.phase = p.phase, state_.done = p.bytesDone, state_.total = p.bytesTotal, state_.file = p.file;
    return !cancelled_;
}

template <class F>
void Work::begin(Kind kind, F&& work) {
    cancel();
    if (thread_.joinable()) thread_.join();
    cancelled_ = false;
    {
        const std::lock_guard hold(lock_);
        state_ = {};
        state_.kind = kind, state_.runs = true;
    }
    thread_ = std::thread([this, work = std::forward<F>(work)] {
        State done;
        try {
            work(done);
        } catch (const std::exception&) {
            done.result.status = done.source.status = install::Status::IoError;
        }
        const std::lock_guard hold(lock_);
        state_.source = done.source, state_.result = done.result, state_.room = done.room;
        state_.runs = false;
    });
}

namespace {
// Of the disk that a folder will be on, which need not be there yet
uint64_t roomAt(fs::path folder) {
    std::error_code error;
    while (!fs::exists(folder, error) && folder.has_parent_path() && folder != folder.parent_path()) folder = folder.parent_path();
    const auto space = fs::space(folder, error);
    return error ? 0 : space.available;
}
}  // namespace

void Work::identify(const fs::path& source, const fs::path& versionsFolder) {
    begin(Kind::Identify, [source, versionsFolder](State& out) { out.source = install::identify(source), out.room = roomAt(versionsFolder); });
}

void Work::install(const fs::path& source, const fs::path& versionsFolder) {
    begin(Kind::Install, [this, source, versionsFolder](State& out) {
        out.source = install::identify(source);
        out.result.status = out.source.status, out.result.version = out.source.version, out.result.file = out.source.file;
        if (out.source.status != install::Status::Ok) return;
        const fs::path folder = versionsFolder / install::versionId(out.source.version);
        out.result = install::install(source, folder, [this](const install::Progress& p) { return progress(p); });
        out.room = roomAt(folder);
    });
}

void Work::verify(const fs::path& folder) {
    begin(Kind::Verify, [this, folder](State& out) { out.result = install::verify(folder, [this](const install::Progress& p) { return progress(p); }); });
}

void Work::uninstall(const fs::path& folder) {
    begin(Kind::Uninstall, [this, folder](State& out) { out.result = install::uninstall(folder, [this](const install::Progress& p) { return progress(p); }); });
}

}  // namespace rerun::launcher
