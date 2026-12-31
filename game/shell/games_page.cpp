#include "shell/games_page.h"

#include <algorithm>
#include <utility>

#include "io/number.h"
#include "shell/news.h"
#include "shell/pages.h"
#include "shell/rooms.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

using online::spy::Listing;

constexpr size_t kFirst = 2;  // the lines before the games
constexpr float kLeft = 290, kGames = 190;
constexpr double kStartled = 0.5;  // seconds without a press after the chosen game went
constexpr float kFoot = 410, kRefreshLeft = 176, kRefreshRight = 284;
constexpr float kAccountLeft = 492, kAccountRight = 632, kAccountTop = 24, kAccountBottom = 83;
constexpr float kTouchLeft = 40, kTouchWide = 116, kTouchJoin = 164;

}  // namespace

std::optional<match::Rules> listedRules(const Listing& game) {
    match::Rules rules = match::Rules::usual(game.rules == "overdrive" ? match::RuleSet::Overdrive : match::RuleSet::Xbox);
    std::array<float, 8> values{};
    size_t many = 0;
    const char *at = game.limits.data(), *const end = at + game.limits.size();
    while (many < values.size() && at < end) {
        const auto [next, error] = readFloat(at, end, values[many]);
        if (error != std::errc() || !(values[many] >= -1 && values[many] <= 10000)) return {};
        many++;
        if (next == end) break;
        if (*next != ',') return {};
        at = next + 1;
    }
    if (many < 6) return {};
    const auto whole = [&](size_t i) { return static_cast<int>(values[i]); };
    rules.smacksToWin = whole(0), rules.gatesToWin = whole(1), rules.flagsAtStart = whole(2), rules.secondsPerFlag = values[3], rules.lapsToWin = whole(4), rules.flagPointsToWin = whole(5);
    if (many > 6) rules.minutes = whole(6);
    if (many > 7) rules.teamSmacksToWin = whole(7);
    else if (game.mode == match::kEventNames[match::eventNumber(pita::GameMode::Smacks, match::Variant::Teams)]) return {};
    return rules;
}

// A game: its event, who hosts it, and how many play there on the tumblers
class GamesPage::Line : public Item {
public:
    Line(Context& context, std::function<void()> does) : Item(context, "", kLeft, 0), does_(std::move(does)) { width = kPlate + kTumblers; }

    void follow(const Listing& listing, bool open) {
        game = listing;
        dim = !open;
        text = (game.original() ? "* " : "") + (game.host.empty() ? game.room : game.host);  // a name stays as it is written
        if (static_cast<int>(game.players) != players_) players_ = static_cast<int>(game.players), wheels_.show(players_, c.now());
        const auto event = match::eventNamed(game.mode).value_or(match::Event{});
        event_ = static_cast<int>(std::ranges::find(kMenuEvents, event) - kMenuEvents.begin()) % static_cast<int>(kMenuEvents.size());
    }
    void draw(Canvas& canvas, double now) const override {
        canvas.picture(selected ? "eveset-medbutton-on" : "eveset-medbutton-off", x, y, x + kPlate, y + 64, {.part = {0, 0, 0.76953125f, 1}});
        const auto [dx, dy] = away();
        canvas.picture(std::string(kEventIcons[static_cast<size_t>(event_)]) + "a", x + 20 + dx, y + dy - 2, x + 50 + dx, y + dy + 34, {.colour = dim ? 0xff707070 : colour::kPicture});
        words(canvas, text, wordColour(), x + 34, kPlate - 34, y + dy);
        wheels_.draw(canvas, x + kPlate, y, now);
        if (selected && !dim) canvas.button(Menu::Accept, x + kPlate + kTumblers + 17, y + 32, pulse(now) * 16);
    }
    bool press(size_t) override {
        if (dim) return c.sounds.play("interfaceerr"), false;
        does_();
        return true;
    }
    int event() const { return event_; }

    Listing game;

private:
    static constexpr float kPlate = 210, kTumblers = 77;
    std::function<void()> does_;
    Tumblers wheels_;
    int event_ = 0, players_ = -1;
};

GamesPage::GamesPage(Context& context, const Directory& directory) : ListPage(context, ""), d_(directory) {
    girder.arrows = false, girder.framed = true;
    host_ = &add<LargeButton>(c.texts["online_create"], 317.0f, 86.0f, [this] { ask_ = Ask::Host; });
    friends_ = &add<Button>(c.texts["party_friends"], 317.0f, 140.0f, [this] { ask_ = Ask::Friends; });
    discord_ = &add<Button>(c.texts["discord_join"], 317.0f, 0.0f, [this] { ask_ = Ask::Discord; });
    follow();
    stack(kGames, kFirst);
    select(0);
}

const Listing* GamesPage::chosen() const {
    const int at = selected();
    return at < static_cast<int>(kFirst) || items[static_cast<size_t>(at)].get() == discord_ ? nullptr : &static_cast<const Line&>(*items[static_cast<size_t>(at)]).game;
}

int GamesPage::event() const {
    if (chosen()) return static_cast<const Line&>(*items[static_cast<size_t>(selected())]).event();
    const match::Event usual{d_.defaults.mode, d_.defaults.variant};
    return static_cast<int>(std::ranges::find(kMenuEvents, usual) - kMenuEvents.begin()) % static_cast<int>(kMenuEvents.size());
}

void GamesPage::follow() {
    const auto& party = d_.company;
    const std::string mates = party.mates.empty() ? std::string() : std::to_string(party.mates.size());
    friends_->say(c.texts[mates.empty() ? "party_friends" : "party"]), friends_->value = mates;
    host_->dim = d_.busy || party.follows();
    const auto name = [](const Item& item) -> const std::string& { return static_cast<const Line&>(item).game.room; };
    const int was = selected();
    const bool last = was >= 0 && items[static_cast<size_t>(was)].get() == discord_;
    std::unique_ptr<Item> discord = std::move(items.back());
    items.pop_back();
    if (!last && was >= static_cast<int>(kFirst)) chosen_ = name(*items[static_cast<size_t>(was)]);
    std::vector<std::unique_ptr<Item>> old(std::make_move_iterator(items.begin() + kFirst), std::make_move_iterator(items.end()));
    items.resize(kFirst);
    bool same = old.size() == d_.games.size();
    for (size_t i = 0; i < d_.games.size(); i++) {
        const Listing& game = d_.games[i];
        const auto known = std::ranges::find_if(old, [&](const auto& item) { return item && name(*item) == game.room; });
        same = same && known != old.end() && known - old.begin() == static_cast<ptrdiff_t>(i);
        items.push_back(known != old.end() ? std::move(*known) : std::make_unique<Line>(c, [this] {
            if (!tapped_ || *tapped_ == selected()) ask_ = Ask::Join;
        }));
        static_cast<Line&>(*items.back()).follow(game, unsuited(c, d_, game).empty() && !d_.busy);
    }
    const int games = static_cast<int>(items.size());
    items.push_back(std::move(discord));
    if (same) return;
    stack(kGames, kFirst);
    if (was < static_cast<int>(kFirst)) return;
    if (last) return forget(), select(games);
    const auto at = std::find_if(items.begin() + kFirst, items.end() - 1, [&](const auto& item) { return name(*item) == chosen_; });
    int to = static_cast<int>(at - items.begin());
    if (to == games) gone_ = c.now(), to = std::min(was, games - 1);
    for (const auto& item : items) item->selected = false;
    forget(), select(to);
}

void GamesPage::onPress(size_t, bool accept) {
    if (!accept) {
        ask_ = Ask::Leave;
        return c.sounds.play("interfacepageturn");
    }
    if (d_.busy || c.now() < gone_ + kStartled) return c.sounds.play("interfaceerr");
    items[static_cast<size_t>(selected())]->press(0);
}

GamesPage::Ask GamesPage::step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    ask_ = Ask::None;
    follow();
    for (size_t p = 0; p < kSeats && ask_ == Ask::None; p++) {
        const Hands& now = hands[p];
        const auto takes = [&](bool Hands::*key) { return now.*key && !(before[p].*key); };
        const auto ask = [&](Ask what) {
            if (d_.busy) c.sounds.play("interfaceerr");
            else ask_ = what, c.sounds.play("interfaceselect");
        };
        if (now.tap) {
            const bool foot = now.y >= 400 && now.y <= 464 && now.x < kLeft;
            if (d_.signOut && now.x >= kAccountLeft && now.x < 640 && now.y >= kAccountTop && now.y < kAccountBottom) ask(Ask::Account);
            else if (foot && touched_) {
                if (now.x >= kTouchLeft && now.x < kTouchLeft + kTouchWide) ask(Ask::Refresh);
                else if (now.x >= kTouchJoin && chosen()) press(p, true);
            } else if (foot && now.x >= kRefreshLeft) ask(Ask::Refresh);
            else if (foot && now.x >= 40) press(p, false);
            else tapped_ = selected(), tap(now.x, now.y), tapped_.reset();
        }
        if (takes(&Hands::up)) move(p, 1, true);
        if (takes(&Hands::down)) move(p, -1, true);
        if (takes(&Hands::start) && d_.signOut) ask(Ask::Account);  // the key for it is one for "accept" too
        else if (takes(&Hands::back)) press(p, false);
        else if (takes(&Hands::again)) ask(Ask::Refresh);  // before "accept": the pad's X is both
        else if (takes(&Hands::accept)) press(p, true);
    }
    girder.icon = std::string(kEventIcons[static_cast<size_t>(event())]) + "a";
    Page::step();
    return ask_;
}

std::string GamesPage::note() const {
    const Texts& t = c.texts;
    if (d_.busy) return t["online_connecting"];
    if (!d_.issue.empty()) return problem(t, d_);
    if (!d_.error.empty()) return d_.error;
    if (const Listing* game = chosen()) return unsuited(c, d_, *game);
    return d_.company.follows() && !selected() ? Texts::fill(t["party_picks"], {d_.company.mates.front().name}) : std::string();
}

void GamesPage::describe(Canvas& canvas, const Listing& game, float bottom) const {
    constexpr float kOne = 76, kThree = 62, kEach = 18;
    const Texts& t = c.texts;
    std::vector<std::string> lines;
    const auto line = [&](std::string text) { lines.push_back(std::move(text)); };
    line(game.series ? t["tournament"] + "  " + t[146 + static_cast<int>(game.series)] : arenaName(t, c.lists, game.arena));
    line(t["online_players"] + ": " + std::to_string(game.players) + "/" + std::to_string(game.capacity) + (game.running ? "  " + t["party_match"] : ""));
    line(t["rule_set"] + ": " + t[game.rules == "overdrive" ? "overdrive_rules" : "xbox_rules"]);
    line(t[0x4b] + ": " + difficultyName(t, game.difficulty));
    if (game.original()) line("* " + t["online_content"] + ": " + t["content_original"]);
    if (game.minutes) line(Texts::fill(t["time_line"], {std::to_string(game.minutes)}));
    if (game.password) line(t["online_password"] + ": " + t["yes"]);
    if (std::string far = game.region + (game.pingMs ? (game.region.empty() ? "" : "  ") + std::to_string(*game.pingMs) + " ms" : ""); !far.empty()) line(std::move(far));

    const auto rules = listedRules(game);
    const std::string goal = rules ? goalWords(t, *rules, event(), true) : view::eventName(t, kMenuEvents[static_cast<size_t>(event())]);
    // First what is said, then the picture as large as there is room for
    const float each = std::min(kEach, 96 / static_cast<float>(lines.size())), top = bottom - each * static_cast<float>(lines.size());
    const float under = boardWords(canvas, goal, kBoardTop, top - 36, 0.875f) + 4;
    const float picture = std::clamp(top - under - 6, 30.0f, game.series ? kThree : kOne);
    const ListedArena* arena = nullptr;
    for (const ListedArena& a : c.lists.arenas)
        if (online::lobby::sameArena(a.level, game.arena)) arena = &a;
    if (game.series) drawArenas(canvas, c, game.series - 1u, {}, under, picture);
    else if (arena) drawArenas(canvas, c, arena->world, arena->place, under, picture);
    boardLines(canvas, lines, top, each);
}

void GamesPage::drawBoard(Canvas& canvas, double) const {
    const Texts& t = c.texts;
    const std::string words = note();
    float bottom = kBoardBottom;
    if (!chosen() && host_->dim && (d_.busy || !selected())) {
        boardWords(canvas, words, kBoardTop, bottom, 1);
        return;
    }
    if (!words.empty()) {
        // As high as it is, at the foot of the board
        constexpr float kScale = 0.8125f, kMost = 96;
        const float high = std::min(canvas.textSize(canvas.wrapped(words, kBoardRight - kBoardLeft, kScale), kScale)[1], kMost);
        boardWords(canvas, words, kBoardBottom - high, kBoardBottom, kScale, colour::kWhite);
        bottom -= high + 6;
    }
    if (const Listing* game = chosen()) return describe(canvas, *game, bottom);
    std::string help;
    if (discord_->selected) help = t["discord_talk"];
    else if (selected()) {
        for (const auto& mate : d_.company.mates) help += (help.empty() ? "" : "\n") + mate.name;
        if (help.empty()) help = t[d_.company.account ? "party_none" : "party_account"];
    } else help = t[d_.games.empty() ? "help_no_games" : "help_host"];
    boardWords(canvas, help, kBoardTop, bottom, 1);
}

void GamesPage::draw(Canvas& canvas, double now) const {
    ListPage::draw(canvas, now);
    const Texts& t = c.texts;
    touched_ = canvas.touching;
    if (touched_) {
        drawTouchBack(canvas, t);
        drawTouchPlate(canvas, t["online_refresh"], kTouchLeft, kFoot, kTouchWide);
        if (chosen() && note().empty()) drawTouchPlate(canvas, t["online_join"], kTouchJoin, kFoot, kTouchWide);
    } else {
        canvas.text("{again} " + t["online_refresh"], colour::kWhite, (kRefreshLeft + kRefreshRight) / 2, kFoot + 6, {.scale = 0.75f, .centred = true, .shadow = true, .small = true, .maxWidth = kRefreshRight - kRefreshLeft});
    }
    if (!d_.signOut) return;
    const float middle = (kAccountLeft + kAccountRight) / 2, wide = kAccountRight - kAccountLeft - 8;
    canvas.text(d_.user, colour::kWhite, middle, 26, {.scale = 0.75f, .centred = true, .shadow = true, .small = true, .maxWidth = wide});
    canvas.text("{start} " + t["own_page"], colour::kWhite, middle, 50, {.scale = 0.75f, .centred = true, .shadow = true, .small = true, .maxWidth = wide});
}

}  // namespace rerun::shell
