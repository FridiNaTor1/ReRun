#pragma once
// Friends and the party: a page that opens over any page of the menus and over a lobby, and what it says on the others.
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "online/spy/browser.h"
#include "online/spy/desk.h"
#include "online/spy/party.h"
#include "shell/hands.h"
#include "shell/keyboard.h"
#include "shell/presses.h"
#include "shell/seating.h"

namespace rerun::shell {

struct Directory;

class PartyPage {
public:
    // `held`: what is down already
    PartyPage(Context& context, Directory& directory, const std::array<Hands, kSeats>& held);
    bool step(const std::array<Hands, kSeats>& hands);  // true: it closes
    void draw(Canvas& canvas) const;
    bool typing() const { return typing_; }
    Shown shown() const { return {{2, typing_, menu_}}; }
    bool typeEvent(const SDL_Event& event);

private:
    // One line of a side, by what it is about: the lists change while the page is open
    enum class Side : uint8_t { Party, Friends };
    struct Action {
        const char* word;
        online::spy::Wish wish;
        bool types = false;  // opens the keyboard
        bool asks = false;   // are you sure
        bool visits = false;  // into the lobby of the friend `wish.id`
    };
    bool shown(Side side) const;
    size_t count(Side side) const;
    size_t place(Side side) const;  // where the chosen one stands now; count() when it has gone
    size_t line(Side side) const;   // the same, or the first
    void choose(Side side, int line);
    std::vector<Action> actions() const;  // for the chosen one, the usual one first
    void open();
    void act(const Action& action);
    const std::string& chosen() const;  // the name
    std::vector<std::string> menu() const;  // its lines
    void press(int line);
    void submit();
    std::string status(const online::spy::Friend& f) const;
    std::string status(const online::spy::Mate& m) const;
    const online::spy::Card* card(const online::spy::Friend& f) const;  // what the account's side knows about the same friend
    const online::spy::Listing* lobby(const online::spy::Friend& f) const;  // that the friend hosts and that we can enter from here
    std::string plays(const online::spy::Friend& f) const;  // what and where, for the words about the chosen one
    int columns() const;                 // of the party's panels
    Box panel(size_t mate) const;
    void turn(int x, int y);             // to the next panel or plate
    void drawParty(Canvas& canvas) const;
    void drawFriends(Canvas& canvas) const;
    void drawMenu(Canvas& canvas) const;  // what can be done with the chosen one
    std::vector<std::string> about() const;  // the chosen one, on the board
    uint8_t face() const;                // of the chosen one

    Context& c;
    Directory& d;
    std::array<Hands, kSeats> last_;
    Side side_ = Side::Friends;
    std::string mate_;     // chosen, by the name
    int64_t friend_ = 0;   // chosen, by the number
    bool menu_ = false;    // its actions are open
    int action_ = 0;
    int first_ = 0;        // the topmost visible friend
    mutable bool touched_ = false;  // what is drawn now: a plate for fingers at the foot
    std::optional<Action> sure_;  // no or yes, in the same menu
    bool typing_ = false;
    Keyboard keyboard_;
    Girder girder_;
    double opened_, noted_ = -1e9;
    uint32_t notes_;
};

// Over the other pages: who invites, what became of the party, and how many are in it
class PartySign {
public:
    void step(Context& context, const Directory& directory, bool read);  // `read`: the page itself shows it
    // `large`: also without news
    void draw(Canvas& canvas, const Context& context, const Directory& directory, bool large);
    bool at(float x, float y) const { return right_ > left_ && x >= left_ && x < right_ && y >= top_ && y < bottom_; }

private:
    std::string says_;
    int64_t from_ = 0;  // the friend whose invitation was shown
    uint8_t avatar_ = 0;
    uint32_t notes_ = 0;
    bool began_ = false;
    double since_ = -1e9, until_ = -1e9;
    float left_ = 0, right_ = 0, top_ = 0, bottom_ = 0;
};

std::string partyNote(const Texts& texts, const online::spy::Company& company);

}  // namespace rerun::shell
