#pragma once
// The list of online games, as a page of the game's own: a plate for each, and the board says what is played there and why nobody can go in.
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "online/spy/browser.h"
#include "shell/directory.h"
#include "shell/hands.h"
#include "shell/items.h"

namespace rerun::shell {

// The rules as far as the list tells them; none where it does not say how the event is won
std::optional<match::Rules> listedRules(const online::spy::Listing& game);

class GamesPage : public ListPage {
public:
    enum class Ask : uint8_t { None, Leave, Host, Join, Friends, Account, Refresh, Discord };
    GamesPage(Context& context, const Directory& directory);

    Ask step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);
    void draw(Canvas& canvas, double now) const override;
    const online::spy::Listing* chosen() const;  // null: one of the lines before or after the games

protected:
    void onPress(size_t player, bool accept) override;
    std::string title() const override { return c.texts["online_rooms"]; }
    void drawBoard(Canvas& canvas, double now) const override;

private:
    class Line;
    void follow();  // the lines are the list's, and the chosen game stays the chosen one wherever it goes
    std::string note() const;  // what keeps somebody from going on, or what has gone wrong
    void describe(Canvas& canvas, const online::spy::Listing& game, float bottom) const;
    int event() const;

    const Directory& d_;
    std::string chosen_;   // the room
    double gone_ = -1e9;   // when it went while it was chosen
    mutable bool touched_ = false;  // what is drawn now: plates for fingers at the foot
    std::optional<int> tapped_;  // what was chosen before a tap
    Ask ask_ = Ask::None;
    Button *host_ = nullptr, *friends_ = nullptr;
    Item* discord_ = nullptr;  // after the last game
};

}  // namespace rerun::shell
