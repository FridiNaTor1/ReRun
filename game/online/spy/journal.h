#pragma once
// What the log says about the connection, for whoever reports a fault: where from and to, how good, and why it ended.
// Machines are numbers in the order in which this one met them. No names, addresses or codes of rooms.
#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <string>

#include "online/service.h"

namespace rerun::online::spy {

class Journal {
public:
    using Time = std::chrono::steady_clock::time_point;
    struct Way {  // to one other machine
        State state = State::Disconnected;
        bool direct = false;
        uint32_t ms = 0, asked = 0, lost = 0;  // the pings since the connection began, one each second
    };
    struct Match {
        Service::Health health;
        uint32_t shown = 0;  // the step that the picture shows
        bool over = false;
    };
    explicit Journal(std::function<void(const std::string&)> say) : say_(std::move(say)) {}

    // Once a step of the menus, while there is a room
    void look(const PageState& state, const std::map<Peer, Way>& ways, const std::optional<Match>& match, Time now);
    void left(const std::string& why, Time now);  // empty: the player's own wish

private:
    struct Machine {
        int number = 0;
        Way last;
        bool told = false;                     // which way it goes
        uint32_t least = 0, most = 0;          // ms since the last line
        uint32_t askedBefore = 0, lostBefore = 0;
    };
    struct Course {  // of a match since the last line
        Time from, line, moved;
        uint32_t shown = 0, corrected = 0;
        unsigned corrections = 0, repairs = 0, halts = 0;
        double longest = 0;
        bool repairing = false, catching = false, moves = false, over = false;
    };
    int number(Peer peer);
    void ways(const PageState& state, const std::map<Peer, Way>& ways);
    void line(Time now);
    void end(const char* how, Time now);

    std::function<void(const std::string&)> say_;
    std::map<Peer, Machine> machines_;
    std::optional<Phase> phase_;
    Peer host_ = 0;
    size_t present_ = 0;
    bool migrating_ = false;
    std::optional<Course> course_;
};

}  // namespace rerun::online::spy
