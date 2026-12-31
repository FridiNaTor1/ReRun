#pragma once
// What the game and the player's account tell each other outside of any room: what is played now (the server counts the play time by it), how the
// friends are doing, who may see that, the picture and the achievements. It has a thread of its own, so that a slow server never holds up a match.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "match/match.h"
#include "online/spy/account.h"

namespace rerun::online::spy {

struct Doing {
    enum class State : uint8_t { Stopped, Menus, Lobby, Match } state = State::Menus;
    std::string mode, place;  // one of match::kEventNames, and the arena's level; empty in the menus
    bool operator==(const Doing&) const = default;
};

// A player as the server shows him to this account
struct Card {
    enum class State : uint8_t { Offline, Menus, Lobby, Match, Hidden } state = State::Offline;
    int64_t id = 0;
    std::string name;
    std::string title, game;                 // what is played, as the server's word and for people; another game counts as well
    std::string mode, place;                 // as in Doing, already checked
    int64_t since = 0, played = 0, last = 0;  // seconds in this game now and altogether, and when it was played last (Unix)
    uint32_t achievements = 0;
    bool here() const { return title == "rerun"; }
    bool operator==(const Card&) const = default;
};

// The server's word. One that a later server may have means that the player is there, no more
Card::State stateOf(std::string_view word);

enum class Privacy : uint8_t { Friends, Everybody, Nobody };

// One request each, for a thread that may wait. The status is the server's: 0 is good, 2 means that the key counts no longer.
constexpr uint8_t kLimited = 4;  // too many requests of this account in a short time
uint8_t report(const Server& server, std::string_view device, const Doing& doing, std::chrono::seconds& next);
uint8_t card(const Server& server, std::string_view device, Card& own);
uint8_t friends(const Server& server, std::string_view device, std::vector<Card>& out);
uint8_t privacy(const Server& server, std::string_view device, std::optional<Privacy> choice, Privacy& now);
uint8_t avatar(const Server& server, std::string_view device, std::optional<uint8_t> choice, uint8_t& now);

class Desk {
public:
    // An errand runs on the desk's thread, in turn, and says what the server's status was. It may throw
    using Errand = std::function<uint8_t(const Server&, std::string_view device)>;

    explicit Desk(Server server, std::chrono::milliseconds apart = std::chrono::seconds(5));
    ~Desk();  // says goodbye first
    Desk(const Desk&) = delete;
    Desk& operator=(const Desk&) = delete;

    // The key of a signed-in player. The number of this sign-in, from 1; nothing: it is the same as before
    std::optional<uint32_t> open(std::string device);
    void close();                   // before the key is given back: waits until the server knows that the game stops
    bool isOpen() const;
    void stop();                    // the goodbye begins; the end of the desk waits for it
    void wait(std::chrono::steady_clock::time_point until);  // for the goodbye, at most so long
    void doing(Doing now);          // goes out at once, but the reports are `apart` at least, and the last one counts
    // For the player of that sign-in alone. False: it is over, or too many wait. A sign-in that ends takes the rest of them along
    bool ask(uint32_t signIn, Errand errand);

private:
    using Clock = std::chrono::steady_clock;
    void run();
    bool tell(std::unique_lock<std::mutex>& guard, const Doing& doing);  // false: the server has had enough for the moment

    Server server_;  // the thread's
    Server& server();
    void unreached();
    const std::chrono::milliseconds apart_;
    mutable std::mutex lock_;
    std::condition_variable wake_, done_;
    std::string device_;
    uint32_t signIn_ = 0;
    Doing now_, told_{Doing::State::Stopped, {}, {}};
    Clock::time_point last_{}, next_{};  // of the reports
    bool reached_ = false;               // the last report arrived
    std::deque<Errand> errands_;
    bool closing_ = false, ended_ = false;
    std::atomic<bool> stop_ = false;
    std::thread thread_;
};

}  // namespace rerun::online::spy
