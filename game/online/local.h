#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include "view/viewer.h"

namespace rerun::online {

// Two programs on this computer. No accounts or directory.
struct LocalOptions {
    std::string address;
    bool hosting = false, hidden = false, sameEditionOnly = false, original = false;
    unsigned steps = 0;
    std::filesystem::path screenshot;
};

class Service;
class LocalRoom {
public:
    LocalRoom(const Disc& disc, const LocalOptions& options, const view::ViewerOptions& wanted);
    ~LocalRoom();
    Service& service();
    void poll(uint64_t nowMs);
    std::shared_ptr<const LevelData> level() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

int localMatch(const Disc& disc, const LocalOptions& options, const view::ViewerOptions& wanted);

}  // namespace rerun::online
