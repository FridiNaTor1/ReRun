#pragma once
// What the server says to all players of this game: one line for the menus, when it restarts, and which release is newer than this one.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "online/spy/account.h"

namespace rerun::online::spy {

struct News {
    std::string text;    // as the server's people wrote it, in one line; often empty
    std::string newest;  // the version of a newer release; empty: this is the newest
    std::optional<uint32_t> restart, update;  // seconds until the server restarts, and until it refuses this version; 0: now
    bool operator==(const News&) const = default;
};

News readNews(std::string_view reply);  // the whole answer with its status; throws when it is none
News news(const Server& server);        // one request; throws without an answer

// Asks on a thread of its own, but only while somebody can see the answer
class NewsDesk {
public:
    using Clock = std::chrono::steady_clock;
    // Once: a page that nobody has signed in on yet, one answer each time it opens. A match asks half as often as the menus
    enum class Often { Once, Menus, Match };
    // `every`: between two answers in the menus
    explicit NewsDesk(Server server, std::chrono::milliseconds every = std::chrono::seconds(60));
    ~NewsDesk();
    NewsDesk(const NewsDesk&) = delete;
    NewsDesk& operator=(const NewsDesk&) = delete;

    void seen(Often often);  // it is on the screen now: called as often as wished
    std::optional<News> take();  // an answer that has come since
    void stop();

private:
    void run();

    Server server_;  // the thread's
    const std::chrono::milliseconds every_;
    std::mutex lock_;
    std::condition_variable wake_;
    std::optional<Clock::time_point> seen_, opened_, answered_;  // answered: or given up
    Often often_ = Often::Once;
    std::optional<News> news_;
    std::atomic<bool> stop_ = false;
    std::thread thread_;
};

}  // namespace rerun::online::spy
