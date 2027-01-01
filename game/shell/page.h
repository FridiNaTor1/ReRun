#pragma once
// A page of the menus. States change in steps of 1/30 s; the picture is drawn for any moment, so what moves is a function of the time.
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "match/match.h"
#include "shell/achievements.h"
#include "shell/canvas.h"
#include "shell/lineup.h"
#include "shell/lists.h"
#include "shell/machine.h"
#include "shell/motion.h"
#include "shell/profile.h"
#include "shell/sounds.h"
#include "data/texts.h"
#include "sim_rate.h"

namespace rerun::shell {

// The original's numbers (0x3ad20), so its code and ours can be read side by side
enum class PageId : uint8_t {
    None = 0,
    Publisher = 3, Studio = 4, AdjustScreen = 7, EventAdjustScreen = 8, Title = 9, MainMenu = 0xa, Credits = 0xb, Films = 0xc, SignIn = 0xd, Event = 0xe, Arena = 0xf,
    Weapons = 0x10, Options = 0x11, EventSettings = 0x12, EventOptions = 0x13, Looks = 0x14, EventLooks = 0x15, Progress = 0x16, EventProgress = 0x17,
    ProgressAfterWin = 0x18, Demo = 0x19, Match = 0x1b,
    // Over a match that stands still: 0x39200
    Pause = 0x1d, RestartAsk = 0x1e, Restart = 0x1f, PauseOptions = 0x20, QuitAsk = 0x21, Quit = 0x22,
    PadLayout = 0x40, PadGone, Saving,  // without a number there
    Display, EndAsk, End, Controls, KeyPlaces, PadPlaces, Awards, Teams, Room, Replays,  // ours
};

constexpr size_t kSeats = 4;  // at one screen

// The order of the events on their page (0x285e58)
constexpr std::array<pita::GameMode, pita::kGameModes> kEvents{pita::GameMode::Smacks, pita::GameMode::Race, pita::GameMode::Flags};
// Behind them those that the later versions have in no menu
constexpr std::array<match::Event, 6> kMenuEvents{{{pita::GameMode::Smacks, match::Variant::Usual}, {pita::GameMode::Race, match::Variant::Usual}, {pita::GameMode::Flags, match::Variant::Usual},
                                                   {pita::GameMode::Smacks, match::Variant::Teams}, {pita::GameMode::Race, match::Variant::Teams}, {pita::GameMode::Flags, match::Variant::Coins}}};
constexpr std::array<const char*, kMenuEvents.size()> kEventIcons{"evesel-iconsmack", "evesel-icongate", "evesel-iconflag", "ours-teamsmack", "ours-teamgate", "ours-pickup"};  // with a: on the screens, b: large

// The recordings of the last matches (keeper.h), for the page that lists them (replays.cpp) and the game that plays one again (theatre.h)
enum class Refusal : uint8_t { None, Unreadable, Edition, Older };  // what keeps one from being shown
struct Replays {
    std::filesystem::path folder;  // empty: none are kept
    std::function<void()> settle;  // until all of them are on the disk
    std::function<bool(const std::string&)> plays;  // a match of this version of the game (Disc::edition) can be shown
    std::optional<std::filesystem::path> wanted;    // to be played now, over the page; the page goes on afterwards
    std::string last;                               // the file's name
    std::set<std::string> sure;                     // played through as they were: not once more unseen
    std::map<std::string, std::pair<Refusal, std::string>> refused;  // since the program began, by that name, with the version that would be needed
};

// What the pages share and what a match is made of
struct State {
    std::array<Profile, kSeats> profiles;                    // of who sits there; without a name: just playing
    std::array<bool, kSeats> stored{};                       // the profile has a file
    std::array<std::optional<match::CharacterId>, kSeats> characters;  // none: nobody plays there
    Settings settings;
    bool touchScreen = false;
    bool onlineAvailable = false, onlineRequested = false;
    Replays replays;
    std::function<void(const std::string&)> openLink;        // in the browser; none without a window
    Machine machine;  // whoever changes the window or the sound goes by this
    Ability ability;
    Asked asked;                                             // the next key or button, for a page
    input::Family shown = input::Family::Xbox;               // whose buttons are used now (devices.h)
    input::Family padShown = input::Family::Xbox;            // the same, of pads only
    std::array<input::Family, kSeats> shownTo{input::Family::Xbox, input::Family::Xbox, input::Family::Xbox, input::Family::Xbox};  // what each player holds
    std::optional<size_t> layoutOf;                          // who has asked for the controls in a match
    match::Rules rules;
    match::Difficulty difficulty = match::Difficulty::ToonPro;  // the menu's, of the first player
    int event = 0;                                           // index in kMenuEvents
    size_t world = 0, arena = 0;                             // both from 0
    std::array<uint8_t, kSeats> teams{};                     // of who plays there, where there are teams; 0: not chosen yet
    std::array<bool, kSeats> racers{};
    std::array<bool, kSeats> pads{};                         // somebody can play there: a pad or the keyboard
    std::array<bool, kSeats> radar{true, true, true, true};  // `drawRadar0` to 3

    match::Event which() const { return kMenuEvents[static_cast<size_t>(event)]; }
    pita::GameMode mode() const { return which().mode; }
    bool teamsPlay() const { return which().variant == match::Variant::Teams; }
    std::string film;                                        // to be played now, over the page; the page goes on afterwards
    // The pages set up an online room, not a match here (room_setup.h)
    struct Room {
        bool original = false;    // only what every edition has
        bool tournament = false;  // three arenas of one world: `arena` does not count
        bool fixed = false;       // for others to look at
    };
    std::optional<Room> room;
    bool allOpen = false;                                    // --unlock-all: the menus take every record as if everything in it were open. The records stay as they are

    Record seen(const Record& record) const { return allOpen ? shell::allOpen(record) : record; }
    Record ownLocks() const;  // the AND of all four records, as the original does it, whoever plays
    Record locks() const { return seen(ownLocks()); }  // of the match and the pages before it
    bool arenaLocked(size_t of, size_t place) const;  // `of`: the world; for the chosen event
    bool load(const Storage& storage, std::string_view name, Profile& into);  // and its volumes and screen (0x3d9f0)
    void usualRules();     // 0x18ee60 for all events
    void usualRules(pita::GameMode mode);
};

struct Context {
    const Texts& texts;
    Sounds& sounds;
    Storage& storage;
    Books& books;
    State& state;
    const Lists& lists;
    const Disc& disc;
    float lineHeight = 0;  // what a line of letters at scale 1 counts, in the original's points (0x131290)
    long steps = 0;  // of the menus since the program began
    double now() const { return static_cast<double>(steps) / kStepsPerSecond; }
    bool later() const { return disc.hasLaterWeapons() && !(state.room && state.room->original); }  // the later versions' weapons, coins and arena can be there
    int events() const;  // how many of kMenuEvents there are: the others need Overdrive's rules, and 52 Pickup its coins
    std::string goalWords(bool narrow) const;  // how the chosen event is won, for its page or for the smaller help beside its settings
};

std::string difficultyWords(const Texts& texts, match::Difficulty difficulty);  // what a page says beside the choice
const std::string& difficultyName(const Texts& texts, match::Difficulty difficulty);
std::string goalWords(const Texts& texts, const match::Rules& rules, int event, bool narrow);  // `event`: in kMenuEvents

class Keyboard;

class Page {
public:
    enum class Result : uint8_t { None, Timeout, Accept, Back };

    explicit Page(Context& context) : c(context), start_(context.now()), lastInput_(context.now()) {}
    virtual ~Page() = default;

    // way +1: left or up, -1: right or down
    void move(size_t player, int way, bool vertical);
    void press(size_t player, bool accept);
    void step();
    // A tap is in the same 640 by 480 coordinates as the page. A swipe goes through move().
    virtual Keyboard* typing(size_t) { return nullptr; }  // what this player writes on
    virtual void submit(size_t) {}
    virtual void tap(float, float) { press(0, true); }
    virtual void draw(Canvas& canvas, double now) const = 0;
    // In place of the same page with other texts, as if it had been there all the time
    virtual void takeOver(const Page& old) { start_ = old.start_, lastInput_ = old.lastInput_, lastMove_ = old.lastMove_; }

    Result result() const { return result_; }
    PageId following() const;  // after result() is there

    // Where it goes on; None: the number after or before this one
    PageId next = PageId::None, back = PageId::None, timeout = PageId::None;
    int who = 0;     // 0: one for all, whoever presses; 1: each player for itself; 2 to 5: only the player 0 to 3
    float idle = 0;  // seconds without an input until Timeout; 0: never

protected:
    virtual void onMove(size_t player, int way, bool vertical) { (void)player, (void)way, (void)vertical; }
    virtual void onPress(size_t player, bool accept);
    virtual void onStep() {}

    void startedBefore(double seconds) { start_ -= seconds; }  // as if the page stood there for so long already
    double lastInput() const { return lastInput_; }
    double since(double now) const { return now - start_; }
    double age() const { return c.now() - start_; }
    void finish(Result result) { result_ = result; }
    void go(PageId page) { next = page, result_ = Result::Accept; }

    Context& c;

private:
    double start_, lastInput_;
    std::array<double, kSeats> lastMove_{-1, -1, -1, -1};
    Result result_ = Result::None;
};

// ---- Parts that several pages draw

// A button of the pad with its word at the bottom (0x1b4e0). `light` < 0: it breathes
enum class Pad : uint8_t { A, B };
struct Hint {
    Argb colour = colour::kWhite;
    bool edge = true, shadow = false;
    float maxWidth = 0;
    bool panel = false;  // of one player's panel. Elsewhere the way back is left out with touch, which has its own button for that
};
void drawHint(Canvas& canvas, double now, float x, float y, float light, std::string_view word, Pad pad, const Hint& hint = {});
void drawTouchPlate(Canvas& canvas, std::string_view words, float x, float y, float width);  // for a finger, in place of a hint
void drawTouchBack(Canvas& canvas, const Texts& texts);  // where Touch::menu takes a finger for the way back

// The large button in steel, 256 x 64, that leads on from the events (0x1e5b0)
void drawPlate(Canvas& canvas, std::string_view words, Argb colour, float left, float top);

// The picture of an avatar (data/avatars.h), whatever the number is, and the same drawn as a square of any size, beside a name for example
std::string avatarPicture(const Lists& lists, int64_t number);
void drawAvatar(Canvas& canvas, const Lists& lists, int64_t number, float left, float top, float size, Argb colour = colour::kWhite);
// A saved game's: its player's avatar; the one that the original makes by itself has the original's own picture
std::string pictureOf(const Context& context, const Storage::Entry& entry);

// The girder with the page's title that falls from above (0x1b870)
class Girder {
public:
    enum class Side : uint8_t { None, Left, Both };
    std::string icon;       // a picture beside the title, or in the frame on the left
    Side beside = Side::None;
    bool framed = false, arrows = false, face = false;  // `face`: the picture in the frame is somebody's, square and always bright
    void step(Sounds& sounds, double age) const;
    void draw(Canvas& canvas, double age, std::string_view title, float maxWidth = 576) const;
};

}  // namespace rerun::shell
