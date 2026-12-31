#pragma once

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>

#include "online/service.h"
#include "shell/account_page.h"
#include "shell/directory.h"
#include "shell/discord_page.h"
#include "shell/games_page.h"
#include "shell/hands.h"
#include "shell/keyboard.h"
#include "shell/linked.h"
#include "shell/news.h"
#include "shell/presses.h"
#include "shell/room_setup.h"
#include "shell/seating.h"
#include "shell/talk.h"
#include "shell/winner.h"

namespace rerun::shell {

std::string roomRefusal(const Texts& texts, online::lobby::Admission reason);
// Why nobody can go in there from here, or the whole party cannot; empty: come in
std::string unsuited(const Context& context, const Directory& directory, const online::spy::Listing& game);
std::string arenaName(const Texts& texts, const Lists& lists, std::string_view level);
std::string lobbyWinner(const online::PageState& state, const Lists& lists, const Texts& texts);

class Rooms {
public:
    Rooms(Context& context, online::Service* service, Directory* directory);
    online::Service* service() const { return directory_ ? directory_->connected : direct_; }
    bool step(const std::array<Hands, kSeats>& hands);  // true to leave online play
    Shown shown() const;
    const Talk& talk() const { return talk_; }
    const GamesPage* list() const { return page_ == Page::Browser ? games_.get() : nullptr; }
    void drawSkip(Canvas& canvas) const;     // over the opening: how many want it to end, and the button for it
    void drawNote(Canvas& canvas, double now) const { noted_.draw(canvas, now); }  // over the match: what the server warns of
    void draw(Canvas& canvas, float ahead = 0);  // `ahead`: of the way to the next step
    bool typing() const;
    bool typeEvent(const SDL_Event& event);
    void loaded();
    bool playing() const;
    // The winner's scene over the arena, on this machine alone. `canvas`: with the pictures of the arena
    bool celebrating() const;
    void celebrate(const std::function<Canvas()>& canvas, const LevelData& arena);
    const WinnersScene* scene() const { return scene_.get(); }
    bool loading() const;
    // The pads that play here, in the order of their seats. The first drives with the page's own keys too.
    std::vector<size_t> pads() const;
    void loadFailed(std::string message) { loadError_ = std::move(message); }

private:
    Context& c;
    online::Service* direct_;
    Directory* directory_;
    enum class Page { Account, Own, Name, Password, Browser, Room, Setup, Chat, Key, Discord, Outdated } page_;
    Page before_ = Page::Browser;  // where the way back from Discord leads
    std::unique_ptr<DiscordPage> discord_;
    void showDiscord() { before_ = std::exchange(page_, Page::Discord), discord_ = std::make_unique<DiscordPage>(c); }
    std::unique_ptr<RoomSetup> setup_;  // on its page, and while its password is typed
    std::unique_ptr<GamesPage> games_;  // as long as nobody signs out: it stands where it was after a lobby
    std::optional<online::spy::Listing> joining_;
    std::array<Hands, kSeats> last_{};
    Keyboard keyboard_;
    std::string password_, loadError_;
    std::string name_;
    std::optional<Linked> linked_;
    Profile* profile() { return linked_ ? linked_->profile() : nullptr; }  // the account's
    std::optional<Watcher> watcher_;
    void progress();
    bool createAccount_ = false;
    std::unique_ptr<SignInPage> signIn_;  // also while a name or a password is typed
    std::unique_ptr<OwnPage> own_;
    double tryAgain_ = 0;  // when, after a lost connection
    bool creating_ = false, leaving_ = false;
    using Place = std::pair<online::Peer, size_t>;
    struct Panel {
        Box from, to;
        double since = -1e9;  // when it began to move
        Box at(double now) const;
    };
    std::map<Place, Panel> boxes_;
    std::vector<Place> others_;  // in the order of their panels: who comes stands at the end, and when somebody goes the last one takes the free place
    Seating seating_;
    struct {
        std::vector<Place> places;
        std::vector<uint8_t> teams;
        std::vector<Box> boxes;
    } stand_;  // who stands where
    double gridSince_ = -1e9;
    float left_ = 0, right_ = 640;  // of the screen
    void arrange(const online::PageState& state);
    std::pair<std::string, Argb> note(const online::PageState& state) const;  // the line over the panels: who has won, the last of the chat, a warning
    NewsSign sign_;
    NewsNote noted_;
    void drawOutdated(Canvas& canvas);
    void drawPage(Canvas& canvas, float ahead);
    Girder girder_;

    void write(Page page);  // on the keyboard
    void wrote(Keyboard::Act act);
    void input(size_t pad, int x, int y, bool accept, bool back, bool start, bool again);
    void driver(size_t seat, int x, bool ready);
    const Profile& player(size_t pad);  // whose settings a pad here goes by
    void seated();     // everybody here has a picture and a driver under the cursor
    void countdown();  // its ticks, and the start when it is over
    int ticked_ = 0;
    decltype(Context::steps) asked_ = 0;
    const online::lobby::Seat* seatOf(size_t pad) const;  // who plays with this pad
    std::string waitsFor(const online::PageState& state) const;
    bool sit(size_t pad, bool there);  // somebody else at this machine comes or goes
    bool canSit(size_t pad) const;
    std::string lacking() const;  // the member that keeps the room at the original content
    RoomSetup::Limits limits() const;
    void setUp(const online::lobby::Settings& settings);
    void setting(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);
    void request();
    bool games(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);  // their list; true: away from it
    void host();
    void join(const online::spy::Listing& game);
    void header(Canvas& canvas, const std::string& name);
    void room(Canvas& canvas, const online::PageState& state, double now);
    bool signIn(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);  // true: away from it
    void own(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);
    SignInPage& signInPage();
    OwnPage& ownPage();
    float keysTop() const, keysLeft() const;  // where the keyboard begins
    Talk talk_;
    float chatWide_ = 600;  // the board and the keys
    int scrolled_ = 0;      // steps that a shoulder has been down
    void scrollChat(const std::array<Hands, kSeats>& hands);
    void type(Canvas& canvas);
    std::string arena(std::string_view level) const;
    std::string place(const online::lobby::Settings& settings, const online::lobby::State* room = nullptr) const;  // the arena, or the tournament
    const std::string& area(unsigned series) const;
    std::unique_ptr<WinnersScene> scene_;
};

}  // namespace rerun::shell
