#pragma once
// The winner's scene over the match that stands still (rh_winController 0x75000, buttons 0x72f20): who has won, a page for everything that this
// has opened, then the table. Its camera is world/winners_camera.h; its sounds and the winner's word go the way of the match's own.
#include <optional>
#include <vector>

#include "match/tournament.h"
#include "shell/canvas.h"
#include "shell/page.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::shell {

// 0x732c0: how something drops in, `t` from 0 to 1: how far it has come, and how it is squeezed and drawn out when it is there
struct Drop {
    float wide = 1, high = 1, way = 1;
};
Drop dropped(float t, float strength);

// Ours, for a match over the network: the names of who played, no second time, and for a tournament its table and what comes next
struct Together {
    std::vector<std::string> names;  // by the number in MatchResult::standings, empty for the computer's
    std::vector<bool> mine;          // the same: played at this machine
    bool tournament = false;
    match::Tournament table;         // with this level
    std::vector<size_t> entrants;    // for each standing its number there
    bool champion = false;           // the scene is about the winner of it all
    bool goesOn = false;
    float seconds = 0;               // until the next level begins by itself
    std::string next;                // its arena
};

class WinnersScene {
public:
    // `arena`: whose pictures and sounds it has; it stays until this is gone
    WinnersScene(const Context& context, const Canvas& canvas, const LevelData& arena, match::Event event, bool demo, std::vector<Opened> opened);

    void tell(Together together) { together_ = std::move(together); }  // before each step

    // After each step of the match
    void step(const world::Picture& picture);
    // 0x72f20: the button that goes on, or the one that wants the match once more. Nothing in the first 2.25 s and 0.25 s after a page has begun
    void press(bool again);
    void hold(bool on, bool again) { held_ = {on, again}; }  // the buttons light up
    enum class End : uint8_t { None, Leave, Again };
    End end() const { return end_; }
    bool replayAt(float x, float y) const;
    bool atTable() const { return page_ >= kTable; }
    bool listens() const { return seen_ && onPage() > 0.25f; }  // press() does something
    bool settled() const { return atTable() && onPage() > 3; }  // everything has come down

    void draw(int width, int height, bool touching = false) const;
    // Of the last step
    const std::vector<world::Heard>& heard() const { return heard_; }
    const std::vector<world::Spoken>& spoken() const { return spoken_; }

private:
    static constexpr size_t kPlaces = 7;  // of a tournament, as many as the original's table has
    static constexpr int kTable = 0x102;  // the original's numbers: 0 who has won, 1 to 0x101 what is open now
    static constexpr int kWeapons = 0x103;  // the later versions': after a Smack Attack what the weapons have brought in

    struct Sign;  // one page's things on their way to the canvas
    const std::string* sprite(std::string_view field) const;
    const std::string* unlockPicture(size_t part, size_t index) const;
    struct Shown {
        std::string text;
        const std::string *picture = nullptr, *second = nullptr;
    };
    Shown shownFor(const Opened& opened) const;
    std::string nameOf(const world::SeenEnd::Row& row) const;
    float seconds() const { return static_cast<float>(stood_) / kStepsPerSecond; }
    float onPage() const { return static_cast<float>(static_cast<int>(stood_) - pageFrom_) / kStepsPerSecond; }
    float tableRate() const;
    void bump() { sound("soundBump"); }
    void sound(std::string_view field);
    void next(bool again);

    void drawGate(const Sign& s) const;
    void drawGirder(const Sign& s) const;
    void drawTable(const Sign& s) const;
    void drawWeapons(const Sign& s) const;
    // A tournament has only its table
    bool last() const { return page_ == kWeapons || (page_ == kTable && (!seen_ || seen_->weapons.empty() || (together_ && (together_->goesOn || together_->tournament)))); }
    // The cars of the page: all as this level has them, or those of a tournament that find a place
    struct Line {
        const pita::Pack* car = nullptr;
        std::string name, sign;  // `sign`: of the player at one machine, "(1P)"
        int score = 0, gained = 0;  // `gained`: in this level of a tournament
        size_t place = 0;           // from 1
        int team = 0;
        bool mine = false;
    };
    struct Block {
        int team = 0, sum = 0, gained = 0;
        size_t place = 0;           // from 1, of a tournament
        std::vector<Line> members;  // the best first
    };
    std::vector<Line> lines() const;
    std::vector<Block> blocks() const;  // of the teams, the best first
    Line lineOf(const world::SeenEnd::Row& row) const;
    Line entrant(size_t index, size_t place) const;
    std::string levelName() const;
    void drawTournament(const Sign& s) const;
    void drawTeams(const Sign& s) const;
    bool crowned(size_t place) const;
    void crown(float x, float y, float half, uint64_t key) const;
    void drawNext(const Sign& s) const;  // in the lower left corner: what goes on, or the buttons
    size_t dropping() const;  // how many come down one after another: the cars, or the teams
    void drawOpened(const Sign& s) const;
    void button(const Sign& s, float x, float y, const std::string& words, int which) const;

    const Context& c_;
    mutable Canvas canvas_;
    const pita::Pack* pack_ = nullptr;      // that has the controller
    const pita::Object* values_ = nullptr;  // its shared half
    match::Event event_;
    std::optional<Together> together_;
    bool demo_;
    std::vector<Opened> opened_;
    std::vector<Shown> shown_;

    std::optional<world::SeenEnd> seen_;
    uint32_t stood_ = 0;
    int page_ = 0;
    int pageFrom_ = 2 * kStepsPerSecond;  // 0x73e60: the first page counts from two seconds on
    float beat_ = 0;
    std::array<bool, 2> held_{};
    End end_ = End::None;
    std::vector<world::Heard> heard_;
    std::vector<world::Spoken> spoken_;
    bool clicked_ = false;
};

}  // namespace rerun::shell
