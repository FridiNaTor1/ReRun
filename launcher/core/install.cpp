#include "install.h"

#include <algorithm>
#include <cerrno>
#include <fstream>
#include <set>

#include "io/text.h"
#include "platform/sha256.h"
#include "source_internal.h"

namespace fs = std::filesystem;

namespace rerun::install {

std::span<const Version> versions() {
    static constexpr Version all[] = {Version::XboxUsa, Version::XboxEur, Version::CubeUsa, Version::CubeEur, Version::Ps2Eur, Version::Ps3Usa, Version::Ps3Eur};
    return all;
}

// Inventories are built in. No list in a destination can authorize deletions.
bool detail::validManifest(std::span<const File> files) {
    std::set<std::string> names;
    for (const auto& file : files) {
        const auto name = file.name;
        if (name.empty() || name.front() == '/' || name.back() == '/' || name.starts_with(".rerun-") ||
            name.find_first_of("\\:\0", 0, 3) != name.npos || !names.insert(lowerText(name)).second ||
            file.hash.size() != 64 || file.hash.find_first_not_of("0123456789abcdef") != name.npos) return false;
        size_t at = 0;
        for (;;) {
            const size_t end = name.find('/', at);
            const auto part = name.substr(at, end - at);
            if (part.empty() || part == "." || part == "..") return false;
            if (end == name.npos) break;
            at = end + 1;
        }
    }
    return !files.empty();
}

namespace {

using detail::File;
using detail::Location;

// An empty directory marks a complete install without adding files to the disc inventory.
// While writing, the directory has a different name and holds the one unfinished file.
fs::path marker(const fs::path& dest, Version version, bool partial) {
    return dest / (".rerun-" + std::string(versionId(version)) + (partial ? ".partial" : ""));
}

struct State {
    Version version = Version::Unknown;
    bool partial = false;
};

State stateOf(const fs::path& dest) {
    if (dest.empty()) throw Status::UnsafeDestination;
    const auto root = fs::symlink_status(dest);
    if (!fs::exists(root)) return {};
    if (!fs::is_directory(root)) throw Status::UnsafeDestination;
    State state;
    for (const auto version : versions()) {
        for (bool partial : {true, false}) {
            const auto path = marker(dest, version, partial);
            const auto status = fs::symlink_status(path);
            if (!fs::exists(status)) continue;
            if (!fs::is_directory(status) || state.version != Version::Unknown || (!partial && !fs::is_empty(path)))
                throw Status::UnsafeDestination;
            if (partial) {
                for (const auto& entry : fs::directory_iterator(path))
                    if (entry.path().filename() != "writing" || !fs::is_regular_file(entry.symlink_status()) ||
                        fs::hard_link_count(entry.path()) != 1) throw Status::UnsafeDestination;
            }
            state = {version, partial};
        }
    }
    return state;
}

// The manifests use slashes. Extended Windows paths need native separators even in the relative part.
fs::path relativeName(const File& file) {
    fs::path name(file.name);
    name.make_preferred();
    return name;
}

// Refuse links and non-files before reading or writing anything below a managed root.
bool regular(const fs::path& root, const fs::path& relative) {
    auto dir = root;
    for (const auto& part : relative.parent_path()) {
        dir /= part;
        const auto status = fs::symlink_status(dir);
        if (!fs::exists(status)) return false;
        if (!fs::is_directory(status)) throw Status::UnsafeDestination;
    }
    const auto status = fs::symlink_status(root / relative);
    if (!fs::exists(status)) return false;
    if (!fs::is_regular_file(status)) throw Status::UnsafeDestination;
    return true;
}

// Free space can change after the initial check. Capture the stream
// error before closing the file or removing the partial copy.
Status writeFailure() {
    return errno == ENOSPC ? Status::NoSpace : Status::IoError;
}

struct Transfer {
    const ProgressFn& progress;
    Progress current;
    std::vector<char> buffer = std::vector<char>(1 << 20);

    void advance(uint64_t bytes) {
        current.bytesDone += bytes;
        if (progress && !progress(current)) throw Status::Cancelled;
    }

    bool matches(const File& file, const Location& from, std::ofstream* output = nullptr) {
        detail::Reader in(from);
        Sha256 hash;
        for (uint64_t left = file.size; left;) {
            const auto n = static_cast<size_t>(std::min<uint64_t>(left, buffer.size()));
            if (!in.read({buffer.data(), n})) throw in.failed() ? Status::IoError : Status::BadData;
            hash.update(buffer.data(), n);
            if (output) {
                errno = 0;
                if (!output->write(buffer.data(), n)) throw writeFailure();
            }
            advance(n);
            left -= n;
        }
        return hash.hex() == file.hash;
    }
};

void run(Result& result, const fs::path& dest, const ProgressFn& progress, const detail::Index* source) {
    const bool installing = source != nullptr;
    if (dest.empty()) throw Status::UnsafeDestination;
    const auto status = fs::symlink_status(dest);
    if (fs::exists(status) && !fs::is_directory(status)) throw Status::UnsafeDestination;
    const auto state = stateOf(dest);
    if (!installing) result.version = state.version;
    if (state.version == Version::Unknown) {
        if (!installing) throw Status::Incomplete;
        if (fs::exists(status) && !fs::is_empty(dest)) throw Status::UnsafeDestination;
    } else if (state.version != result.version) throw Status::WrongVersion;

    const auto files = detail::manifest(result.version);
    if (!detail::validManifest(files)) throw Status::UnsafeDestination;
    Transfer transfer{progress, {Progress::Phase::Checking, 0, 0}};
    for (const auto& file : files) transfer.current.bytesTotal += file.size;
    std::vector<File> needed;
    uint64_t copyBytes = 0, growth = 0;
    for (const auto& file : files) {
        result.file = file.name;
        transfer.current.file = file.name;
        const auto path = dest / relativeName(file);
        const bool exists = regular(dest, relativeName(file));
        const auto oldSize = exists ? fs::file_size(path) : 0;
        if (exists && oldSize == file.size) {
            if (transfer.matches(file, {path, 0, file.size})) {
                result.filesKept++;
                continue;
            }
        } else transfer.advance(file.size);
        needed.push_back(file);
        if (!installing) result.damaged.emplace_back(file.name);
        // The old file stays until the entire replacement has passed its hash.
        result.bytesNeeded = std::max(result.bytesNeeded, growth + file.size);
        growth += file.size - std::min<uint64_t>(oldSize, file.size);
        copyBytes += file.size;
    }
    result.file.clear();
    if (!installing) {
        if (state.partial) throw Status::Incomplete;
        if (!needed.empty()) throw Status::BadData;
        return;
    }
    if (needed.empty() && !state.partial) return;

    fs::create_directories(dest);
    const auto partial = marker(dest, result.version, true);
    const auto complete = marker(dest, result.version, false);
    const auto temp = partial / "writing";
    if (state.partial && regular(partial, "writing")) {
        if (fs::hard_link_count(temp) != 1) throw Status::UnsafeDestination;
        fs::remove(temp);
    }
    if (fs::space(dest).available < result.bytesNeeded) throw Status::NoSpace;
    if (state.version == Version::Unknown) {
        if (!fs::create_directory(partial)) throw Status::UnsafeDestination;
    } else if (!state.partial) fs::rename(complete, partial);
    transfer.current = {Progress::Phase::Copying, 0, copyBytes};
    for (const auto& file : needed) {
        result.file = file.name;
        transfer.current.file = file.name;
        const auto path = dest / relativeName(file);
        fs::create_directories(path.parent_path());
        try {
            errno = 0;
            std::ofstream out(temp, std::ios::binary);
            if (!out) throw writeFailure();
            if (!transfer.matches(file, source->at(lowerText(file.name)), &out)) throw Status::BadData;
            errno = 0;
            out.close();
            if (!out) throw writeFailure();
            fs::rename(temp, path);
        } catch (...) {
            std::error_code ignored;
            fs::remove(temp, ignored);
            throw;
        }
        result.filesWritten++;
    }
    result.file.clear();
    fs::rename(partial, complete);
}

Result process(Version version, const fs::path& dest, const ProgressFn& progress, const detail::Index* source) {
    Result result{Status::Ok, version};
    try {
        run(result, dest, progress, source);
    } catch (Status status) {
        result.status = status;
    } catch (const fs::filesystem_error& e) {
        result.status = e.code() == std::errc::no_space_on_device ? Status::NoSpace : Status::IoError;
    }
    return result;
}

}  // namespace

Installed installed(const fs::path& dest) {
    try {
        const auto state = stateOf(dest);
        return {state.version, state.version != Version::Unknown && !state.partial};
    } catch (Status) {
        return {};
    } catch (const fs::filesystem_error&) {
        return {};
    }
}

bool allThere(const fs::path& dest) {
    const Installed found = installed(dest);
    if (!found.complete) return false;
    try {
        for (const auto& file : detail::manifest(found.version))
            if (!regular(dest, relativeName(file)) || fs::file_size(dest / relativeName(file)) != file.size) return false;
        return true;
    } catch (Status) {
        return false;
    } catch (const fs::filesystem_error&) {
        return false;
    }
}

Result uninstall(const fs::path& dest, const ProgressFn& progress) {
    Result result;
    try {
        const auto state = stateOf(dest);
        result.version = state.version;
        if (state.version == Version::Unknown) throw Status::Incomplete;
        const auto files = detail::manifest(state.version);
        if (!detail::validManifest(files)) throw Status::UnsafeDestination;
        const auto partial = marker(dest, state.version, true);

        // Check the entire tree before removing even one file. A symlink in
        // a later subdirectory must leave earlier files and the marker alone.
        std::set<fs::path, std::greater<>> dirs;
        Progress step{Progress::Phase::Removing, 0, 0};
        for (const auto& file : files) {
            result.file = file.name;
            regular(dest, relativeName(file));
            for (auto dir = relativeName(file).parent_path(); !dir.empty(); dir = dir.parent_path())
                dirs.insert(dir);
            step.bytesTotal += file.size;
        }
        result.file.clear();
        if (!state.partial) fs::rename(marker(dest, state.version, false), partial);
        for (const auto& file : files) {
            result.file = file.name;
            step.file = file.name;
            if (progress && !progress(step)) throw Status::Cancelled;
            if (regular(dest, relativeName(file)) && fs::remove(dest / relativeName(file))) ++result.filesRemoved;
            step.bytesDone += file.size;
        }
        result.file.clear();
        step.file = {};
        if (progress && !progress(step)) throw Status::Cancelled;
        if (regular(partial, "writing")) fs::remove(partial / "writing");
        for (const auto& dir : dirs) {
            const auto path = dest / dir;
            if (fs::is_directory(fs::symlink_status(path)) && fs::is_empty(path)) fs::remove(path);
        }
        fs::remove(partial);
        if (fs::is_empty(dest)) fs::remove(dest);
    } catch (Status status) {
        result.status = status;
    } catch (const fs::filesystem_error&) {
        result.status = Status::IoError;
    }
    return result;
}

Result install(const fs::path& source, const fs::path& dest, const ProgressFn& progress) {
    detail::Index index;
    const auto info = detail::inspect(source, index);
    if (info.status != Status::Ok) return {info.status, info.version, 0, 0, 0, info.file};
    return process(info.version, dest, progress, &index);
}

Result verify(const fs::path& dest, const ProgressFn& progress) {
    return process(Version::Unknown, dest, progress, nullptr);
}

}  // namespace rerun::install
