#pragma once
// Achievements: which there are, who counts for them, and what each profile has. None of it is part of a match. A watcher reads what the steps
// of a match report, the same from a recording; the book of a profile lies in a file of its own beside it.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "match/deed.h"
#include "match/match.h"
#include "shell/profile.h"

namespace rerun::shell {

// ---- What there is

// What a step has reported, for one of the players
struct Moment {
    const match::MatchSetup& setup;
    const match::MatchResult& result;
    std::span<const match::Deed> deeds;  // of everybody
    size_t player;
    bool decided;  // the first step with a winner
    size_t world;  // the arena's
    const Record* record;  // of the player's profile, this match included; null: there is none here
    const match::Standing* standing() const;  // the player's
    bool won() const { return decided && result.standings.at(*result.winner).player == player; }
};

// Counts for one player in one match
class Counter {
public:
    virtual ~Counter() = default;
    virtual void step(const Moment& moment) = 0;

    int count = 0;                // so far in this match
    std::set<std::string> parts;  // of those that are made of different ones, in one word each: an arena, a weapon ...
};

struct Achievement {
    enum class Kind : uint8_t {
        Count,  // `goal` in one match; 1: it happens or not
        Parts,  // `goal` different ones, in as many matches as it takes
        Alike,  // the same, of those whose words have the same beginning before the /
    };
    std::string id;  // in the files; its picture is game/shell/achievements/ID.png
    std::string words;  // its title and text in the port's texts are this with .name and .detail
    Kind kind = Kind::Count;
    int goal = 1;
    bool hidden = false;               // a player is not told of it before it is achieved
    std::vector<std::string> levels;   // that it takes; not every version of the game has them all
    bool overdrive = false;            // the Xbox version's rules have not what it takes
    std::function<std::unique_ptr<Counter>()> counter;  // none: nothing can count for it yet
};

const std::vector<Achievement>& achievements();

// ---- Who counts

struct Gain {
    size_t player;       // index in MatchSetup::players
    size_t achievement;  // index in the list
    int count = 0;       // reached in this match
    std::set<std::string> parts;  // new ones
};

class Watcher {
public:
    // Both stay as they are until this is gone; `world`: of the arena
    Watcher(const std::vector<Achievement>& list, const match::MatchSetup& setup, size_t world);
    // After each step; only what is more than before. `records` by the player, null for whoever has no profile here
    std::vector<Gain> step(const match::MatchResult& result, std::span<const match::Deed> deeds, std::span<const Record* const> records = {});

private:
    struct Watched {
        size_t player, achievement;
        std::unique_ptr<Counter> counter;
        int told = 0;
        std::set<std::string> toldParts;
    };
    const match::MatchSetup& setup_;
    size_t world_;
    std::vector<Watched> all_;
    bool decided_ = false;
};

// ---- What a profile has

class Book {
public:
    struct Entry {
        std::optional<int64_t> achieved;  // seconds since 1970, UTC
        int count = 0;                    // the most in one match
        std::set<std::string> parts;
        bool operator==(const Entry&) const = default;
    };

    const Entry& operator[](std::string_view id) const;
    bool has(const Achievement& a) const { return (*this)[a.id].achieved.has_value(); }
    int progress(const Achievement& a) const;  // 0 to its goal
    // True when it is achieved with that
    bool add(const Achievement& a, const Gain& gain, int64_t now);
    // Of the same player on another computer, or an older one: everything that one of the two has, the earliest date, the highest count. In
    // whatever order several are put together, the outcome is the same. What only both together have reached gets its date from settle()
    void merge(const Book& other);
    void settle(const std::vector<Achievement>& list, int64_t now);
    bool operator==(const Book&) const = default;

private:
    friend std::string write(const Book&);
    friend bool read(std::string_view, Book&);
    std::map<std::string, Entry, std::less<>> entries_;  // also those of a newer program that we do not know
};
std::string write(const Book& book);
bool read(std::string_view text, Book& out);  // false: not a whole file

// The books of the profiles in a folder, each beside its profile. Files are written by a thread, so no step waits for the disk
class Books {
public:
    explicit Books(std::filesystem::path folder) : folder_(std::move(folder)) {}
    ~Books() { keep(), wait(); }
    Books(const Books&) = delete;
    Books& operator=(const Books&) = delete;

    const Book& of(const std::string& profile);
    bool add(const std::string& profile, const Achievement& a, const Gain& gain, int64_t now);
    void merge(const std::string& profile, const Book& other, int64_t now);
    void keep();  // what has changed goes to the disk
    void wait();  // until it is there
    void forget(const std::string& profile);  // with its files

private:
    struct Open {
        Book book;
        bool changed = false;
    };
    Open& open(const std::string& profile);
    std::filesystem::path folder_;
    std::map<std::string, Open> open_;
    std::future<void> writing_;
};

}  // namespace rerun::shell
