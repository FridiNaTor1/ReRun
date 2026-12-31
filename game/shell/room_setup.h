#pragma once
// The settings of an online room, on the pages that a match at one screen is set up with: the event's rules, and beside them the
// events, the arenas and the weapons. What a room has besides (who may come in) is a second page of the same kind.
#include <array>
#include <memory>
#include <string>

#include "online/lobby/lobby.h"
#include "shell/hands.h"
#include "shell/page.h"

namespace rerun::shell {

class RoomSetup {
public:
    enum class Ask : uint8_t { None, Leave, Password, Apply };
    struct Limits {
        bool creating = false;  // there is no room yet
        bool editable = false;  // else only to look at
        int least = 1, most = static_cast<int>(match::kMaxPlayers);  // players
        std::string lacks;      // who keeps the room at what every edition has
        bool operator==(const Limits&) const = default;
    };
    // `drivers`: of who plays at this machine
    RoomSetup(Context& menus, online::lobby::Settings settings, const Limits& limits, const std::array<std::optional<match::CharacterId>, kSeats>& drivers);
    ~RoomSetup();

    const online::lobby::Settings& settings() const { return settings_; }
    void password(bool there) { settings_.password = there; }
    void limit(const Limits& limits);
    void follow(const online::lobby::Settings& settings);  // somebody else has changed them
    Ask step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);
    void draw(Canvas& canvas, double now) const;
    PageId page() const { return at_; }

private:
    class Lines;
    friend class Lines;
    void open(PageId page);
    void take();  // from the settings into what the pages show, and back
    void give();
    void agree();  // what cannot go together
    int usualMinutes() const;
    bool crowded() const { return capacity_ > match::Rules::kManyCars; }
    std::string shape() const;  // another one: the lines are made anew
    bool boss() const { return match::isBossBash(state_.world, state_.arena); }

    Context& menus_;
    online::lobby::Settings settings_;
    Limits limits_;
    State state_;
    Context context_;
    int capacity_ = 0;
    bool endless_ = false, ownTime_ = false;  // 52 Pickup of many cars; its time is ours
    PageId at_ = PageId::None;
    std::unique_ptr<Page> page_;
    std::string shape_;
    std::array<int, 2> line_{};  // of the two pages, when they were last open
    Ask ask_ = Ask::None;
};

}  // namespace rerun::shell
