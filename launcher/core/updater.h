#pragma once
// Looks for a newer version and loads it, on a thread of its own.
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "update.h"

namespace rerun::launcher {

class Updater {
public:
    enum class Phase : uint8_t { Idle, Looking, None, There, Loading, Loaded, Failed };
    struct State {
        Phase phase = Phase::Idle;
        std::string version, notes, page;  // of the newest
        bool canReplace = false;           // else only its page can be opened
        std::string whyNot;                // a line of launcher/lang
        uint64_t done = 0, total = 0;
        std::string key, detail;           // Failed
        update::Plan plan;                 // Loaded
    };
    ~Updater();
    void look();
    void load();  // of There
    void cancel() { cancelled_ = true; }
    State state() const;
    bool busy() const {
        const Phase phase = state().phase;
        return phase == Phase::Looking || phase == Phase::Loading;
    }

private:
    void begin(Phase phase);
    mutable std::mutex lock_;
    State state_;
    std::optional<update::Release> release_;
    std::atomic<bool> cancelled_ = false;
    std::thread thread_;
};

}  // namespace rerun::launcher
