#pragma once
// Keeps the last matches, for the list of them (shell/replays.h) and so that somebody who has seen a mistake can hand over what led to it. Each step
// costs a copy of its inputs; every ten seconds what is new goes to a thread that packs it and writes it behind the rest: no step ever waits for the
// disk, and a long match costs no more than a short one.
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "match/replay_file.h"
#include "sim_rate.h"

namespace rerun::shell {

class Keeper {
public:
    static constexpr size_t kMatches = 30;  // of those here and as many of those online, besides those that somebody wants to keep
    static constexpr std::string_view kEnding = ".rec";
    static constexpr std::string_view kOnline = "_online";
    // By 1.0.1 and earlier: a host of another version led it, and what it corrected is not in the file
    static constexpr std::string_view kCorrected = "_online-corrected";
    static constexpr std::string_view kMarked = "_kept";  // at the end of the name: it stays until somebody deletes it

    static constexpr uint32_t kEvery = 10 * kStepsPerSecond;  // so long at most is lost when the program breaks off

    explicit Keeper(std::filesystem::path folder);
    ~Keeper();  // after the last file is written
    Keeper(const Keeper&) = delete;
    Keeper& operator=(const Keeper&) = delete;

    void begin(match::ReplayAbout about);  // another match: another file, and the oldest of its kind goes when there are too many
    // Every step, with all of the match so far. What comes after its end is no part of it. `corrections`: what a host of another version has changed
    // since the last call; `repairs`: another number: what came before has changed, too (online/session/timeline.h)
    void follow(const match::Recording& match, const match::MatchResult& result, std::vector<match::Correction> corrections = {}, uint32_t repairs = 0);
    void ended();       // it is over, somebody has left it, or its connection is gone
    void settle();      // waits until all of it is on the disk

    static bool ours(const std::string& name);  // what somebody has put there under another name stays there
    static std::string timeOf(const std::string& name) { return name.substr(0, 19); }  // 2026-12-31_21-47-26

private:
    struct Work {
        std::filesystem::path file;
        std::vector<uint8_t> start;  // not empty: a new file, or all of it once more
        match::ReplayPart part;
        size_t players = 0;
        std::optional<match::ReplayEnd> end;
    };
    void hand(std::optional<match::ReplayEnd> end = {});
    void run();
    void write(const Work& work);
    void thin(const std::filesystem::path& file) const;

    std::filesystem::path folder_, file_;
    std::string last_;  // the time in the last file's name
    match::ReplayAbout about_;
    match::ReplayPart part_;  // what the thread has not got yet
    uint32_t steps_ = 0, repairs_ = 0;
    size_t halts_ = 0, changes_ = 0, hashes_ = 0;  // so many of the match are on their way already
    bool fresh_ = false, over_ = false;
    std::mutex lock_;
    std::condition_variable wake_, done_;
    std::vector<Work> waiting_;
    bool ends_ = false, writes_ = false;
    std::filesystem::path broken_;  // of the thread: nothing more goes into a file that could not be written
    std::thread thread_;
};

}  // namespace rerun::shell
