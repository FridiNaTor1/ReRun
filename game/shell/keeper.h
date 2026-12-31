#pragma once
// Keeps the recordings of the last matches, so that somebody who has seen a mistake can hand over what led to it. A thread of its own writes
// them: no step ever waits for the disk.
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "match/recording.h"
#include "sim_rate.h"

namespace rerun::shell {

class Keeper {
public:
    static constexpr size_t kMatches = 5;  // of those here and as many of those online
    static constexpr std::string_view kOnline = "_online";
    static constexpr std::string_view kCorrected = "_online-corrected";  // a host of another edition led it: played again it goes another way

    static constexpr uint32_t kEvery = 10 * kStepsPerSecond;  // so long at most is lost when the program breaks off

    explicit Keeper(std::filesystem::path folder);
    ~Keeper();  // after the last file is written
    Keeper(const Keeper&) = delete;
    Keeper& operator=(const Keeper&) = delete;

    void begin(std::string_view kind = {});   // another match: another file, and the oldest of the kind goes when there are too many
    void take(const match::Recording& match);  // all of it so far, in place of what the file had
    // A match online, in every step. It goes with its connection, whenever that is, so what is new in it is copied each time.
    // `corrected`: by a host of another edition
    void follow(const match::Recording& match, bool over, bool corrected);
    void ended();  // it is over, or its connection is gone

private:
    struct Work {
        std::filesystem::path file;
        match::Recording match;
    };
    void run();
    void write(const Work& work) const;

    std::filesystem::path folder_, file_;
    std::string last_;  // the time in the last file's name
    match::Recording online_;
    bool corrected_ = false;
    std::mutex lock_;
    std::condition_variable wake_;
    std::vector<Work> waiting_;  // one for each file at most
    bool ends_ = false;
    std::thread thread_;
};

}  // namespace rerun::shell
