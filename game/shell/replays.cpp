// The page of the last matches: which there are, what is known of each, and what can be done with it. Playing one is the game's (theatre.h).
#include <algorithm>
#include <map>
#include <utility>

#include "art/drawing.h"
#include "match/replay_file.h"
#include "platform/log.h"
#include "shell/keeper.h"
#include "shell/pages.h"
#include "shell/rooms.h"
#include "shell/theatre.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

namespace fs = std::filesystem;

constexpr float kLeft = 290, kTop = 100;

// Ours: a pin
void drawPin(Canvas& canvas, float x, float y, float half) {
    static const std::string name = "replay pin";
    if (!canvas.owns(name))
        canvas.own(name, art::render(art::readDrawing(R"(<svg viewBox="0 0 32 32"><path d="M16 18 L16 30" stroke="#ddd" stroke-width="3" fill="none"/><path d="M9 3 L23 3 L21 11 L26 18 L6 18 L11 11 Z" fill="#eae035" stroke="#111" stroke-width="2"/></svg>)"), 64, 64));
    canvas.turned(name, x, y, half, half, {.colour = colour::kWhite});
}

struct Kept {
    fs::path file;
    std::string name;  // of the file
    match::ReplayHead head;
    bool online = false, marked = false;
    Refusal refusal = Refusal::None;
    std::string edition;  // that would be needed
};

// A match: its event and when it was. The pin: it stays
class Line : public Item {
public:
    Line(Context& context, const Kept& kept, std::function<void()> does) : Item(context, "", kLeft, 0), kept_(kept), does_(std::move(does)) {
        width = 320;
        const std::string time = Keeper::timeOf(kept.name);  // 2026-12-31_21-47-26
        text = time.substr(0, 10) + "  " + time.substr(11, 2) + ":" + time.substr(14, 2);
        const match::Event event{kept.head.about.setup.mode, kept.head.about.setup.variant};
        event_ = static_cast<size_t>(std::ranges::find(kMenuEvents, event) - kMenuEvents.begin()) % kMenuEvents.size();
    }
    void draw(Canvas& canvas, double now) const override {
        constexpr float kPlate = 256, kIcon = 36;
        canvas.picture(selected ? "eveset-longbutton-on" : "eveset-longbutton-off", x, y, x + kPlate, y + 64);
        const auto [dx, dy] = away();
        canvas.picture(std::string(kEventIcons[event_]) + "a", x + 20 + dx, y + dy - 2, x + 50 + dx, y + dy + 34, {.colour = dim ? 0xff707070 : colour::kPicture});
        words(canvas, text, wordColour(), x + kIcon, kPlate - kIcon - (kept_.marked ? 20 : 0), y + dy);
        if (kept_.marked) drawPin(canvas, x + kPlate - 34 + dx, y + dy + 16, 9);
        if (selected) canvas.button(Menu::Accept, x + kPlate + 32, y + 32, pulse(now) * 19.2f);
    }
    bool press(size_t) override {
        c.sounds.play("interfaceselect");
        does_();
        return true;
    }

private:
    const Kept& kept_;
    std::function<void()> does_;
    size_t event_ = 0;
};

class ReplaysPage : public ListPage {
public:
    explicit ReplaysPage(Context& context) : ListPage(context, context.texts["replays"]) {
        if (c.state.replays.settle) c.state.replays.settle();
        read();
        list();
    }
    void takeOver(const Page& old) override { Page::takeOver(old); }  // `last` says where it stood

private:
    enum class Stand : uint8_t { List, One, Ask };

    void read() {
        kept_.clear();
        std::error_code error;
        for (const auto& entry : fs::directory_iterator(c.state.replays.folder, error)) {
            const std::string name = entry.path().filename().string();
            if (!Keeper::ours(name) || !name.ends_with(Keeper::kEnding)) continue;
            Kept one{.file = entry.path(), .name = name};
            const std::string stem = name.substr(0, name.size() - Keeper::kEnding.size());
            one.marked = stem.ends_with(Keeper::kMarked);
            try {
                one.head = match::readReplayHead(one.file);
            } catch (const std::exception& wrong) {
                log::print("replays: %s: %s", name.c_str(), wrong.what());
                one.refusal = Refusal::Unreadable;
            }
            one.online = one.head.about.online || stem.find(Keeper::kOnline) != std::string::npos;
            const std::string& edition = one.head.about.edition;
            if (one.refusal == Refusal::None && !one.head.old && c.state.replays.plays && !c.state.replays.plays(edition)) one.refusal = Refusal::Edition, one.edition = edition;
            kept_.push_back(std::move(one));
        }
        std::ranges::sort(kept_, std::greater(), &Kept::name);
        recall();
    }
    // What has come out since the program began
    void recall() {
        for (Kept& one : kept_)
            if (const auto known = c.state.replays.refused.find(one.name); known != c.state.replays.refused.end()) std::tie(one.refusal, one.edition) = known->second;
    }

    // What it does makes the items anew: not before they are through with the press
    Button& button(const std::string& words, void (ReplaysPage::*does)()) { return add<Button>(words, kLeft, 0.0f, [this, does] { later_ = [this, does] { (this->*does)(); }; }); }
    void begin(Stand stand) {
        stand_ = stand;
        forget();
        items.clear();
    }
    void list() {
        begin(Stand::List);
        size_t at = 0;
        for (size_t i = 0; i < kept_.size(); i++) {
            Line& line = add<Line>(kept_[i], [this, i] { later_ = [this, i] { one(i); }; });
            line.dim = kept_[i].refusal != Refusal::None;
            if (kept_[i].name == c.state.replays.last) at = i;
        }
        stack(kTop);
        if (!items.empty()) select(static_cast<int>(at));
    }
    void one(size_t at) {
        at_ = at;
        c.state.replays.last = kept_[at].name;
        begin(Stand::One);
        const Texts& t = c.texts;
        const bool refused = kept_[at].refusal != Refusal::None;
        button(t["replay_watch"], &ReplaysPage::watches).dim = refused;
        button(t[kept_[at].marked ? "replay_let_go" : "replay_keep"], &ReplaysPage::mark);
        button(t["delete"], &ReplaysPage::ask);
        stack(kTop + 44);
        select(refused ? 2 : 0);
    }
    void ask() {
        begin(Stand::Ask);
        button(c.texts[0x79], &ReplaysPage::up);
        button(c.texts[0x78], &ReplaysPage::remove);
        stack(kTop + 44);
        select(0);
    }
    void up() {
        if (stand_ == Stand::Ask) return one(at_), select(2);
        list();
    }

    void watches() {
        c.state.replays.wanted = kept_[at_].file;
        list();
    }
    // The pin is in the file's name
    void mark() {
        Kept& kept = kept_[at_];
        std::string stem = kept.name.substr(0, kept.name.size() - Keeper::kEnding.size());
        if (kept.marked) stem.resize(stem.size() - Keeper::kMarked.size());
        else stem += Keeper::kMarked;
        const std::string name = stem + std::string(Keeper::kEnding);
        const fs::path file = kept.file.parent_path() / name;
        std::error_code error;
        if (fs::exists(file, error)) return c.sounds.play("interfaceerr");
        fs::rename(kept.file, file, error);
        if (error) return log::print("replays: %s: %s", kept.name.c_str(), error.message().c_str()), c.sounds.play("interfaceerr");
        auto& refused = c.state.replays.refused;
        if (auto known = refused.extract(kept.name)) known.key() = name, refused.insert(std::move(known));
        kept.file = file, kept.name = name, kept.marked = !kept.marked;
        one(at_), select(1);
    }
    void remove() {
        std::error_code error;
        fs::remove(kept_[at_].file, error);
        if (error) return log::print("replays: %s: %s", kept_[at_].name.c_str(), error.message().c_str()), c.sounds.play("interfaceerr");
        kept_.erase(kept_.begin() + static_cast<ptrdiff_t>(at_));
        c.state.replays.last = kept_.empty() ? std::string() : kept_[std::min(at_, kept_.size() - 1)].name;
        list();
    }

    void onPress(size_t from, bool accept) override {
        if (!accept && stand_ != Stand::List) return c.sounds.play("interfacepageturn"), up();
        if (!accept) return Page::onPress(from, false);
        if (items.empty()) return;
        ListPage::onPress(from, true);
        if (const auto later = std::exchange(later_, {})) later();
    }
    void onMove(size_t from, int way, bool vertical) override {
        ListPage::onMove(from, way, vertical);
        if (stand_ == Stand::List && selected() >= 0) c.state.replays.last = kept_[static_cast<size_t>(selected())].name;
    }
    void onStep() override {
        ListPage::onStep();
        if (c.state.replays.refused.size() != refusals_) {  // back from one that could not be shown
            refusals_ = c.state.replays.refused.size();
            recall();
            for (size_t i = 0; i < items.size() && stand_ == Stand::List; i++) items[i]->dim = kept_[i].refusal != Refusal::None;
        }
    }

    const Kept* chosen() const {
        if (kept_.empty()) return nullptr;
        return &kept_[stand_ == Stand::List ? static_cast<size_t>(std::max(selected(), 0)) : at_];
    }
    std::string title() const override { return c.texts["replays"]; }

    std::string result(const Kept& kept) const {
        const Texts& t = c.texts;
        const auto& setup = kept.head.about.setup;
        if (!kept.head.end) return {};
        const match::ReplayEnd& end = *kept.head.end;
        if (!end.over) return t["replay_left"];
        if (end.team && setup.teams()) return Texts::fill(t["team_wins"], {view::teamName(t, end.team)});
        std::string name = end.winner && *end.winner < setup.players.size() ? setup.players[*end.winner].name : std::string();
        const bool driver = !kept.online || name.empty();
        if (driver && end.character && *end.character < c.lists.characters.size()) name = c.lists.characters[*end.character].name;
        return name.empty() ? std::string() : Texts::fill(t["wins"], {name, ""});
    }

    void drawBoard(Canvas& canvas, double) const override {
        constexpr float kEach = 18, kPicture = 72, kNames = 46;
        const Texts& t = c.texts;
        const Kept* kept = chosen();
        if (!kept) return void(boardWords(canvas, t["replays_none"], kBoardTop, kBoardBottom, 1));
        float bottom = kBoardBottom;
        const std::string why = stand_ == Stand::Ask ? t["replay_delete_ask"] : refusalWords(t, kept->refusal, kept->edition);
        if (!why.empty()) {
            constexpr float kScale = 0.8125f, kMost = 100;
            const float high = std::min(canvas.textSize(canvas.wrapped(why, kBoardRight - kBoardLeft, kScale), kScale)[1], kMost);
            boardWords(canvas, why, kBoardBottom - high, kBoardBottom, kScale, colour::kWhite);
            bottom -= high + 6;
        }
        if (kept->refusal == Refusal::Unreadable) return;
        const auto& setup = kept->head.about.setup;
        std::vector<std::string> lines{arenaName(t, c.lists, setup.level)};
        const uint32_t seconds = kept->head.steps / kStepsPerSecond;
        lines.push_back(t[kept->online ? "replay_online" : "replay_here"]);
        lines.push_back(t["online_players"] + ": " + std::to_string(setup.players.size()));
        lines.push_back(t["replay_length"] + ": " + std::to_string(seconds / 60) + (seconds % 60 < 10 ? ":0" : ":") + std::to_string(seconds % 60));
        if (std::string words = result(*kept); !words.empty()) lines.push_back(std::move(words));
        const auto& seats = kept->head.about.seats;
        if (kept->head.end && kept->head.end->over && !seats.empty() && !setup.teams()) {
            int best = 0;
            for (const uint8_t seat : seats)
                if (seat < kept->head.end->places.size() && kept->head.end->places[seat] && (!best || kept->head.end->places[seat] < best)) best = kept->head.end->places[seat];
            if (best) lines.push_back(Texts::fill(t["replay_place"], {std::to_string(best), std::to_string(kept->head.end->cars)}));
        }
        std::string names;
        if (kept->online)
            for (const match::Player& player : setup.players)
                if (!player.name.empty()) names += (names.empty() ? "" : ", ") + player.name;
        const float heading = boardWords(canvas, view::eventName(t, {setup.mode, setup.variant}), kBoardTop, kBoardTop + 26, 1) + 2;
        const float each = std::min(kEach, (bottom - heading) / static_cast<float>(lines.size()));
        const float left = bottom - heading - each * static_cast<float>(lines.size());
        const ListedArena* arena = nullptr;
        for (const ListedArena& a : c.lists.arenas)
            if (online::lobby::sameArena(a.level, setup.level)) arena = &a;
        const float under = names.empty() ? 0 : std::min(kNames, std::max(left - 44, 0.0f));
        const float picture = std::min(kPicture, left - under - 6);
        float top = heading;
        if (arena && picture > 28) drawArenas(canvas, c, arena->world, arena->place, heading, picture), top += picture + 6;
        boardLines(canvas, lines, top, each);
        if (under > 14) drawNames(canvas, names, setup.players.size(), top + each * static_cast<float>(lines.size()) + 2, under);
    }
    // As many as there is room for
    static void drawNames(Canvas& canvas, const std::string& names, size_t many, float top, float high) {
        constexpr float kScale = 0.6f;
        const float wide = kBoardRight - kBoardLeft;
        std::string words = canvas.wrapped(names, wide, kScale, true);
        for (size_t shown = many; canvas.textSize(words, kScale, true)[1] > high && shown > 1;) {
            shown--;
            size_t end = 0;
            for (size_t i = 0; i < shown; i++) end = names.find(", ", end + (i ? 2 : 0));
            if (end == std::string::npos) continue;
            words = canvas.wrapped(names.substr(0, end) + " +" + std::to_string(many - shown), wide, kScale, true);
        }
        canvas.text(words, colour::kWhite, kBoardLeft, top, {.scale = kScale, .small = true, .maxWidth = wide});
    }

    std::vector<Kept> kept_;
    Stand stand_ = Stand::List;
    size_t at_ = 0, refusals_ = 0;
    std::function<void()> later_;
};

}  // namespace

std::unique_ptr<Page> makeReplays(Context& context, PageId from) {
    auto page = std::make_unique<ReplaysPage>(context);
    static_cast<Page&>(*page).back = from;
    return page;
}

}  // namespace rerun::shell
