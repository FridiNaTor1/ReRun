#pragma once
// The menus from the start of the program to a match and back. Inputs go in, a MatchSetup comes out; after the match its result
// comes back in. The original starts its program anew at each of these borders; here only structures pass on.
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "shell/awards.h"
#include "shell/hands.h"
#include "shell/page.h"
#include "shell/presses.h"
#include "shell/winner.h"

namespace rerun::shell {

struct Departure {
    match::MatchSetup setup;  // without its seed
    std::vector<match::Seat> seats;
    size_t world = 0, arena = 0;
    match::NumberSet lockedWeapons;  // by the players' own records: what the arena can still open for them
};

// The weapons that an arena opens for its winner (l0_WeaponId0 and 1 of its rh_winController), if they were locked when it began
std::vector<int> arenaWeapons(const LevelData& data, std::string_view level, const match::NumberSet& locked);

class Shell {
public:
    // `allOpen`: see State
    Shell(const Disc& disc, view::Flat& flat, Storage storage, Sounds& sounds, bool allOpen = false, std::string_view language = {});
    ~Shell();

    // 1/30 s. `opening`: the match shows its opening, and what the keys do in a match waits until its end (0x1847d0)
    void step(const std::array<Hands, kSeats>& hands, bool opening = false);
    // Between Begin and End of a frame; `ahead` of the next step, 0 to 1
    void draw(int width, int height, float ahead, std::span<const view::HudBounds> hud = {});

    // A match is to begin: once. From then on the menus are away until returned()
    std::optional<Departure> departure();
    // While it runs: its pages stand over it, and as long as one is there the match stands still
    bool inMatch() const { return away_.has_value(); }
    bool halts() const { return away_ && page_; }
    enum class Order : uint8_t { None, Restart, Leave, End };  // End: of the program
    Order order() { return std::exchange(order_, Order::None); }
    // The pause without a key: when nobody has played for half an hour (`playerIdleDelay`), for the last of them; ours, when another window
    // gets the keyboard, for everybody (-1). A match with others elsewhere is never to be stopped by this: whoever makes one leaves the call out
    void pause(int pad);
    // After each step. When somebody has won, the winner's record gets what it opens, once
    void watch(const match::MatchResult& result, std::span<const match::Deed> deeds, const std::vector<int>& arenaWeapons);
    void tell(size_t seat, const Achievement& a);  // the message, and nothing else
    // The winner's scene, when the match stands still, over everything else; `arena` is the match's
    void celebrate(const world::Picture& picture, const LevelData& arena);
    const WinnersScene* scene() const { return scene_.get(); }
    void restarted();
    void music();     // the pages' own, from its beginning
    void returned();  // the match is over or was left: the menus go on
    // Before Begin and after it: a picture while the match is made, `done` of 0 to 1 (0x19ca0)
    void drawLoading(int width, int height, float done);
    void drawLoading(int width, int height, float done, std::string_view level);  // of a replay
    // Seconds until the match that nobody plays is over (0x197aa0); null while somebody plays
    std::optional<float> demoLeft(float ahead) const;

    // A film is to be played: once. The menus wait, their last picture stays, until filmOver()
    struct FilmWanted {
        std::string name;
        float after = 0;  // seconds that the page before it stays, loading included
    };
    std::optional<FilmWanted> film() { return std::exchange(film_, std::nullopt); }
    bool filmSkipped() { return std::exchange(filmSkipped_, false); }  // since the last call somebody has pressed A or start
    void filmOver();

    Keyboard* typing() { return page_ ? page_->typing(0) : nullptr; }
    void submit() { if (typing()) page_->submit(0); }
    PageId page() const { return at_; }
    Shown shown() const;
    void open(PageId page);  // a page at once, for tests
    void toMain() { keepChanges(), open(PageId::MainMenu); }  // somebody is called away from a page
    void play(std::string film) { state_.film = std::move(film); }  // over the page that is open, for tests
    void waitForBooks() { books_.wait(); }  // before another reader opens the files
    State& state() { return state_; }
    Context& pageContext() { return context_; }
    Canvas& pageCanvas() { return canvas_; }
    Canvas canvasOf(const LevelData& arena) { return Canvas(flat_, font_, small_, arena); }
    const Texts& texts() const { return texts_; }
    const std::string& language() const { return texts_.language(); }
    Touch touch;
    bool driving() const { return away_ && !away_->setup.demo && !page_ && !scene_; }
    const LevelData& level() const { return data_; }  // the menus' own

private:
    struct Kept {
        Settings settings;
        match::Rules rules;
        match::Difficulty difficulty;
        std::array<std::optional<input::Family>, kSeats> buttons;
        std::array<uint8_t, kSeats> avatars;
        bool operator==(const Kept&) const = default;
    };
    std::unique_ptr<Page> make(PageId page);
    void drawLoading(int width, int height, float done, size_t world, size_t place, bool demo);
    void leave();
    void leaveAlone();  // for the demonstration
    void atEnd(const std::array<Hands, kSeats>& now, const std::array<Hands, kSeats>& old);
    void watchDemo(const std::array<Hands, kSeats>& now, const std::array<Hands, kSeats>& old);
    void pageOver();    // of the menus
    void showFilm(FilmWanted film, PageId next);
    void boardOver();   // of a page over the match
    bool keepChanges();  // false while the saving page handles a failed write
    void saveFirst(PageId next, std::optional<size_t> player);  // the page that says so, if there is something
    void decided(const match::MatchResult& result, const std::vector<int>& arenaWeapons);
    void count(const match::MatchResult& result, std::span<const match::Deed> deeds);  // for the achievements
    void drawMessages(float ahead, std::span<const view::HudBounds> hud);
    Kept wishes() const;
    MenuButtons buttons(double now) const;  // for the page that is open
    std::string save();  // the name of the first whose file could not be written

    LevelData data_;
    view::Flat& flat_;
    view::Text font_, small_;
    Canvas canvas_;
    void speak();  // the language that is wanted
    void again();  // the same page made anew, where it stood
    std::string spoken_ = "en";
    Texts texts_;
    Sounds& sounds_;
    Storage storage_;
    Books books_;
    State state_;
    Lists lists_;
    Context context_;
    std::unique_ptr<Page> page_;
    PageId at_ = PageId::None, before_ = PageId::None;
    std::array<Hands, kSeats> held_{};
    std::optional<Departure> departure_;
    std::optional<Departure> away_;  // the match that is played now
    Order order_ = Order::None;
    std::optional<FilmWanted> film_;
    bool filming_ = false, filmSkipped_ = false;
    PageId afterFilm_ = PageId::None;  // None: the page goes on
    bool openingShown_ = false;
    PageId optionsFrom_ = PageId::Options;  // where our pages lead back to
    int pausedBy_ = -1;  // only this player may use the pages over the match; -1: everybody
    std::optional<long> decidedAt_;  // step of the menus' clock
    long demoLeft_ = 0;              // steps
    size_t demoWorld_ = 0;           // 0x2b8424: whose first arena the next demonstration shows
    bool changed_ = true;            // 0x2b8275: a page of options was open, or the program has just begun
    std::optional<size_t> won_;      // the place of who won the match and may keep what it opens
    std::optional<Watcher> watcher_;  // of away_
    std::array<AwardMessages, kSeats> messages_;  // by the seat
    std::unique_ptr<WinnersScene> scene_;
    std::vector<Opened> opened_;  // by this match, for its winner
    uint32_t foundLooks_ = 0;     // `renderUnlockFlags`: in this match, by somebody who did not have them
    bool themePlayed_ = false;
    bool fromProgress_ = false;  // 0x2b8400: the match was chosen there, so the way back leads there too
    Kept kept_;  // as it was when it was last saved
};

}  // namespace rerun::shell
