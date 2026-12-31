#include "shell/room_setup.h"

#include <algorithm>
#include <utility>

#include "online/lobby/series.h"
#include "shell/pages.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

using online::lobby::kAreas;
using online::lobby::sameArena;
using pita::GameMode;

constexpr int kAreaNames = 147;
constexpr float kChoices = 282, kButtons = 317;

std::string everythingLater(const Context& c) {
    std::string names = c.texts["boss_bash"];
    for (const ListedWeapon& weapon : c.lists.weapons)
        if (weapon.later) names += ", " + weapon.name;
    return names;
}

}  // namespace

// The lines of both pages. They change what the event's pages change: the State beside the settings
class RoomSetup::Lines : public ListPage {
public:
    Lines(RoomSetup& setup, bool room) : ListPage(setup.context_, ""), s_(setup), room_(room) {
        const Texts& t = c.texts;
        const std::vector<Choice::Option> yesNo{{t["yes"], 1}, {t["no"], 0}};
        // Nine lines of the event have to fit, the last one a large button
        const float pitch = room ? 40.0f : 37.0f;
        float y = room ? 96.0f : 92.0f;
        const auto entry = [&](Item& item, const char* help, bool fixed = false) {
            if (help) item.help = [&t, help] { return t[help]; };
            item.fixed = fixed || !s_.limits_.editable;
            y += pitch;
        };
        const auto button = [&](const std::string& text, PageId page) -> Button& { return add<Button>(text, kButtons, y, [this, page] { go(page); }); };
        const auto number = [&](const std::string& text, int& value, int least, int most, int by) -> Number& {
            Number& made = add<Number>(text, kChoices, y, value, least, most, by);
            made.mostWidth = 326, made.place();
            return made;
        };
        match::Rules& rules = c.state.rules;
        if (room) {
            entry(number(t["online_players"], s_.capacity_, s_.limits_.least, s_.limits_.most, 1), nullptr);
            items.back()->help = [this] {
                const auto phones = static_cast<int>(online::lobby::kPhoneLimit);
                return s_.capacity_ > phones ? Texts::fill(c.texts["online_phone"], {std::to_string(phones)}) : c.texts["help_players"];
            };
            Choice& computers = add<Choice>(t[0x84], kChoices, y, [this](int on) { c.state.rules.computerCars = on != 0; });
            computers.fill(yesNo, rules.computerCars);
            entry(computers, "help_computers");
            unique_ = &add<Choice>(t["online_unique"], kChoices, y, [this](int on) { s_.settings_.unique = on != 0; });
            unique_->fill(yesNo, s_.settings_.unique);
            entry(*unique_, "help_unique");
            time_ = &add<Choice>(t["time_limit"], kChoices, y, [this](int minutes) {
                match::Rules& now = c.state.rules;
                if (!now.minutes && minutes) minutes = s_.usualMinutes(), time_->set(minutes);  // switched on
                now.minutes = minutes, s_.ownTime_ = false;
            });
            std::vector<Choice::Option> times{{t["no"], 0}};
            for (int minutes = 5; minutes <= match::Rules::kMostMinutes; minutes += 5) times.push_back({Texts::fill(t["time_minutes"], {std::to_string(minutes)}), minutes});
            time_->fill(times, rules.minutes);
            entry(*time_, nullptr);
            time_->help = [this] {
                const match::Rules& now = c.state.rules;
                if (!now.minutes && s_.crowded()) return timeIsWise();
                return c.texts[c.state.mode() == GameMode::Flags && !now.overdrive() ? "help_time_flags" : "help_time"];
            };
            Choice& content = add<Choice>(t["online_content"], kChoices, y, [this](int original) { c.state.room->original = original != 0; });
            content.fill({{t["content_all"], 0}, {"* " + t["content_original"], 1}}, c.state.room->original);
            entry(content, nullptr, !c.disc.hasLaterWeapons() || !s_.limits_.lacks.empty());
            content.help = [this] { return contentNote(); };
            Button& password = add<Button>(t["online_password"], kButtons, y, [this] {
                if (s_.settings_.password) s_.settings_.password = false;
                else s_.ask_ = Ask::Password;
            });
            password_ = &password;
            entry(password, "help_password", !s_.limits_.creating);
        } else {
            Button& event = button(t["event"], PageId::Event);
            event.value = view::eventName(t, c.state.which());
            entry(event, nullptr);
            Button& arena = button(t["arena"], PageId::Arena);
            arena.value = placeName();
            entry(arena, nullptr);
            Choice& series = add<Choice>(t["tournament"], kChoices, y, [this](int on) { c.state.room->tournament = on != 0; });
            series.fill(yesNo, c.state.room->tournament);
            entry(series, "help_tournament");
            goal(y);
            entry(*items.back(), nullptr, c.state.which().variant == match::Variant::Coins);
            Choice& difficulty = add<Choice>(t[0x4b], kChoices, y, [this](int value) { c.state.difficulty = static_cast<match::Difficulty>(value); });
            difficulty.fill({{t[0x37], 0}, {t[0x38], 1}, {t[0x39], 2}}, static_cast<int>(c.state.difficulty));
            entry(difficulty, nullptr);
            difficulty.help = [this] { return difficultyWords(c.texts, c.state.difficulty); };
            Choice& set = add<Choice>(t["rule_set"], kChoices, y, [this](int value) {
                match::Rules& now = c.state.rules;
                now.set = static_cast<match::RuleSet>(value);
                now.smacksToWin = match::Rules::usual(now.set).smacksToWin;
            });
            set.fill({{t["overdrive_rules"], static_cast<int>(match::RuleSet::Overdrive)}, {t["xbox_rules"], static_cast<int>(match::RuleSet::Xbox)}}, static_cast<int>(rules.set));
            entry(set, rules.overdrive() ? "help_overdrive_rules" : "help_xbox_rules");
            Button& weapons = button(t[130], PageId::Weapons);
            int all = 0, on = 0;
            for (const ListedWeapon& w : c.lists.weapons) {
                if (w.later && (!c.later() || !rules.overdrive())) continue;
                all++, on += !rules.weaponsOff.has(static_cast<size_t>(w.number));
            }
            weapons.value = std::to_string(on) + "/" + std::to_string(all);
            entry(weapons, "help_weapons"), weapons.fixed = false;  // there everybody may look
            Button& others = button(t["room"], PageId::Room);
            entry(others, "help_room"), others.fixed = false;
            if (s_.limits_.editable) add<LargeButton>(t[s_.limits_.creating ? "online_create" : "accept"], kButtons, y + 8, [this] { s_.ask_ = Ask::Apply; });
        }
        girder.arrows = false, girder.framed = true;
        girder.icon = std::string(kEventIcons[static_cast<size_t>(c.state.event)]) + "a";
        back = PageId::EventSettings;
        show();
        select(std::clamp(s_.line_[room_], 0, static_cast<int>(items.size()) - 1));
    }
    // As if it had been there for a while: under the arenas when they go up again
    void hangs() { startedBefore(2); }

protected:
    void onStep() override { show(), s_.line_[room_] = selected(), ListPage::onStep(); }
    std::string title() const override {
        if (room_) return c.texts["room"];
        return std::lrint(age() * 0.5) & 1 ? c.texts[0x70] : view::eventName(c.texts, c.state.which());
    }
    void drawBoard(Canvas& canvas, double) const override {
        constexpr float kNarrow = 0.875f;
        if (room_) {
            boardWords(canvas, help(), kBoardTop, kBoardBottom, 1);
            return;
        }
        const State& s = c.state;
        const std::string own = help(), note = own.empty() && !s.rules.minutes && s_.crowded() ? timeIsWise() : own;
        std::string goal = c.goalWords(true);
        if (s.rules.minutes) goal += "\n" + Texts::fill(c.texts["time_line"], {std::to_string(s.rules.minutes)});
        const float under = boardWords(canvas, goal, kBoardTop, 234, 1) + 4;
        const float picture = s.room->tournament ? 62 : 76;
        const float top = note.empty() ? (under + kBoardBottom - picture) / 2 : under;
        drawArenas(canvas, c, s.world, s.room->tournament ? std::nullopt : std::optional(s.arena), top, picture);
        if (!note.empty()) boardWords(canvas, note, top + picture + 6, kBoardBottom, kNarrow);
    }

private:
    void goal(float y) {
        const Texts& t = c.texts;
        match::Rules& rules = c.state.rules;
        const auto number = [&](const std::string& text, int& value, int least, int most, int by) {
            Number& made = add<Number>(text, kChoices, y, value, least, most, by);
            made.mostWidth = 326, made.place();
        };
        const match::Event which = c.state.which();
        if (which.variant == match::Variant::Coins) return number(view::eventName(t, which), coins_ = rules.goal(which.mode, which.variant), 0, 100, 1);
        if (which.variant == match::Variant::Teams && which.mode == GameMode::Smacks) return number(t[0x86], rules.teamSmacksToWin, 300, 1500, 100);
        switch (which.mode) {
            case GameMode::Smacks: return number(t[0x86], rules.smacksToWin, rules.overdrive() ? 100 : 300, 1000, 100);
            case GameMode::Race:
                if (rules.overdrive()) return number(t["laps_to_win"], rules.lapsToWin, 2, 20, 1);
                return number(t[0x85], rules.gatesToWin, 10, 50, 10);
            case GameMode::Flags: break;
        }
        if (rules.overdrive()) return number(t["flag_points_to_win"], rules.flagPointsToWin, 10, 55, 5);
        add<Choice>(t[0x7e], kChoices, y, [this](int seconds) { c.state.rules.secondsPerFlag = static_cast<float>(seconds); })
            .fill({{t[0x3a], -1}, {t[0x3b], 200}, {t[0x3c], 100}, {t[0x3d], 60}}, static_cast<int>(rules.secondsPerFlag));
    }
    std::string timeIsWise() const { return Texts::fill(c.texts["time_wise"], {std::to_string(match::Rules::kManyCars)}); }
    std::string placeName() const {
        if (c.state.room->tournament) return c.texts[kAreaNames + static_cast<int>(c.state.world)];
        const ListedArena* arena = c.lists.arena(c.state.world, c.state.arena);
        return arena ? arena->name : std::string();
    }
    std::string contentNote() const {
        const Texts& t = c.texts;
        if (!c.disc.hasLaterWeapons()) return Texts::fill(t["needs_later"], {everythingLater(c)});
        if (!c.state.room->original) return t["content_only"];
        if (!s_.limits_.lacks.empty()) return Texts::fill(t["content_held"], {s_.limits_.lacks});
        return Texts::fill(t["online_original"], {everythingLater(c)});
    }
    void show() {
        if (!room_) return;
        const bool few = s_.capacity_ <= static_cast<int>(online::lobby::kUniqueLimit);
        if (!few) s_.settings_.unique = false;
        unique_->set(s_.settings_.unique), unique_->fixed = !few || !s_.limits_.editable;
        time_->set(c.state.rules.minutes);
        password_->value = c.texts[s_.settings_.password ? "yes" : "no"];
    }

    RoomSetup& s_;
    bool room_;
    int coins_ = 0;
    Choice *unique_ = nullptr, *time_ = nullptr;
    Button* password_ = nullptr;
};

RoomSetup::RoomSetup(Context& menus, online::lobby::Settings settings, const Limits& limits, const std::array<std::optional<match::CharacterId>, kSeats>& drivers)
    : menus_(menus), settings_(std::move(settings)), limits_(limits),
      context_{menus.texts, menus.sounds, menus.storage, menus.books, state_, menus.lists, menus.disc, menus.lineHeight, menus.steps} {
    state_.allOpen = true;  // online everything is
    state_.characters = drivers;
    state_.touchScreen = menus.state.touchScreen;
    take();
    open(PageId::EventSettings);
}

RoomSetup::~RoomSetup() = default;

void RoomSetup::take() {
    state_.rules = settings_.rules, state_.difficulty = settings_.difficulty;
    state_.room = State::Room{settings_.content == "xbox", settings_.series != 0, !limits_.editable};
    state_.event = static_cast<int>(std::find(kMenuEvents.begin(), kMenuEvents.end(), match::Event{settings_.mode, settings_.variant}) - kMenuEvents.begin()) % static_cast<int>(kMenuEvents.size());
    state_.world = state_.arena = 0;
    if (settings_.series) state_.world = settings_.series - 1u;
    else
        for (const ListedArena& arena : menus_.lists.arenas)
            if (sameArena(arena.level, settings_.arena)) state_.world = arena.world, state_.arena = arena.place;
    capacity_ = settings_.capacity;
}

void RoomSetup::agree() {
    if (state_.event >= context_.events()) state_.event = static_cast<int>(static_cast<size_t>(state_.event) % kEvents.size());
    if (state_.room->tournament) {
        if (state_.world >= kAreas) state_.world = 0;
        if (boss()) state_.arena = 0;
    } else if (boss() && !(context_.later() && state_.rules.overdrive())) state_.world = state_.arena = 0;
    capacity_ = std::clamp(capacity_, std::min(limits_.least, limits_.most), limits_.most);
    // 52 Pickup of many cars has a time by itself, until somebody chooses another
    const bool endless = state_.which().variant == match::Variant::Coins && capacity_ > match::Rules::kManyForCoins;
    if (endless && !endless_ && !state_.rules.minutes) state_.rules.minutes = match::Rules::kCoinMinutes, ownTime_ = true;
    else if (!endless && endless_ && std::exchange(ownTime_, false)) state_.rules.minutes = 0;
    endless_ = endless;
}

int RoomSetup::usualMinutes() const { return state_.which().variant == match::Variant::Coins ? match::Rules::kCoinMinutes : match::Rules::kMinutes; }

void RoomSetup::give() {
    settings_.rules = state_.rules, settings_.difficulty = state_.difficulty;
    settings_.mode = state_.which().mode, settings_.variant = state_.which().variant;
    if (state_.room->original != (settings_.content == "xbox")) settings_.content = state_.room->original ? "xbox" : "ps2";
    settings_.series = state_.room->tournament ? static_cast<uint8_t>(state_.world + 1) : 0;
    if (settings_.series) settings_.arena = online::lobby::seriesArena(settings_.series, 0);
    else if (const ListedArena* arena = menus_.lists.arena(state_.world, state_.arena)) settings_.arena = arena->level;
    settings_.capacity = static_cast<uint8_t>(capacity_);
    if (settings_.capacity > online::lobby::kUniqueLimit) settings_.unique = false;
}

std::string RoomSetup::shape() const {
    std::string out;
    for (const int one : {state_.event, static_cast<int>(state_.world), static_cast<int>(state_.arena), static_cast<int>(state_.rules.set), int(state_.room->original), int(state_.room->tournament),
                          int(limits_.editable), int(limits_.creating), limits_.least, limits_.most, int(limits_.lacks.empty())})
        out += std::to_string(one) + ",";
    return out;
}

void RoomSetup::open(PageId page) {
    const bool fromArenas = at_ == PageId::Arena;
    at_ = page;
    std::unique_ptr<Page> before = std::move(page_);
    switch (page) {
        case PageId::Event: page_ = makeEvent(context_, false); break;
        case PageId::Arena: page_ = makeArena(context_, std::move(before)); break;
        case PageId::Weapons: page_ = makeWeapons(context_); break;
        default: {
            auto lines = std::make_unique<Lines>(*this, page == PageId::Room);
            if (fromArenas) lines->hangs();
            page_ = std::move(lines);
            shape_ = shape();
        }
    }
}

void RoomSetup::limit(const Limits& limits) {
    if (limits == limits_) return;
    limits_ = limits;
    state_.room->fixed = !limits.editable;
}

void RoomSetup::follow(const online::lobby::Settings& settings) {
    if (settings == settings_) return;
    settings_ = settings;
    take();
    shape_.clear();
}

RoomSetup::Ask RoomSetup::step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    context_.steps = menus_.steps;
    ask_ = Ask::None;
    for (size_t p = 0; p < kSeats; p++) {
        const Hands& now = hands[p];
        const auto takes = [&](bool Hands::*key) { return now.*key && !(before[p].*key) && page_->result() == Page::Result::None; };
        if (now.tap && page_->result() == Page::Result::None) {
            // The pads' buttons at the foot of a page can be touched too (Shell::step)
            const bool foot = now.y >= 400 && now.y <= 464;
            if (foot && now.x >= 40 && now.x < 182) page_->press(p, false);
            else if (foot && now.x >= 440 && now.x < 630 && (at_ == PageId::Weapons || at_ == PageId::Arena)) page_->press(p, true);
            else page_->tap(now.x, now.y);
        }
        if (takes(&Hands::up)) page_->move(p, 1, true);
        if (takes(&Hands::down)) page_->move(p, -1, true);
        if (takes(&Hands::left)) page_->move(p, 1, false);
        if (takes(&Hands::right)) page_->move(p, -1, false);
        if (takes(&Hands::accept)) page_->press(p, true);
        if (takes(&Hands::back)) page_->press(p, false);
    }
    page_->step();
    if (limits_.editable) agree(), give();
    const bool lines = at_ == PageId::EventSettings || at_ == PageId::Room;
    if (page_->result() != Page::Result::None) {
        const bool back = page_->result() == Page::Result::Back;
        if (at_ == PageId::EventSettings && back) return Ask::Leave;
        open(back ? PageId::EventSettings : page_->following());
    } else if (lines && shape() != shape_) {  // the same page with other lines, where it stood
        const std::unique_ptr<Page> old = std::move(page_);
        open(at_);
        page_->takeOver(*old);
    }
    return ask_;
}

void RoomSetup::draw(Canvas& canvas, double now) const {
    page_->draw(canvas, now);
    if (canvas.touching) drawTouchBack(canvas, menus_.texts);
}

}  // namespace rerun::shell
