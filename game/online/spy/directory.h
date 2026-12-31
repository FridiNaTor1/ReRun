#pragma once

#include <memory>

namespace rerun {
class Disc;
namespace shell { struct RunOptions; }

namespace online::spy {
struct Config;
// Owns the directory, worker and joined service for the duration of shell::run.
class DirectoryOwner {
public:
    DirectoryOwner(const Config& config, const Disc& disc, shell::RunOptions& options, bool original);
    ~DirectoryOwner();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
}
