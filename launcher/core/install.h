#pragma once

#include "source.h"

#include <functional>
#include <span>
#include <vector>

namespace rerun::install {

struct Installed {
    Version version = Version::Unknown;  // absent, unreadable or conflicting markers
    bool complete = false;
};

// Marker only, without checking the disc files.
Installed installed(const std::filesystem::path& dest);
// Complete, and every file still there with its size: quick, asked before the game starts. verify reads them all.
bool allThere(const std::filesystem::path& dest);
std::span<const Version> versions();

struct Progress {
    enum class Phase { Checking, Copying, Removing };
    Phase phase;
    uint64_t bytesDone, bytesTotal;  // within this phase
    std::string_view file;           // valid during the callback
};
using ProgressFn = std::function<bool(const Progress&)>;  // return false to cancel

struct Result {
    Status status = Status::Ok;
    Version version = Version::Unknown;
    uint64_t bytesNeeded = 0;  // additional free space for install or repair
    uint32_t filesKept = 0, filesWritten = 0;
    std::string file;          // relative name on failure
    std::vector<std::string> damaged;  // verify: missing or different files
    uint32_t filesRemoved = 0;
};

// Synchronous. Use one writer per destination. Start with an empty or new folder.
// Repeat with the same edition to resume or repair. The result preserves the disc layout.
Result install(const std::filesystem::path& source, const std::filesystem::path& dest,
               const ProgressFn& progress = {});
// Needs no source. Only Ok means a complete, checked install.
Result verify(const std::filesystem::path& dest, const ProgressFn& progress = {});

// Removes only managed files. Cancellation leaves a resumable partial marker.
Result uninstall(const std::filesystem::path& dest, const ProgressFn& progress = {});

}  // namespace rerun::install
