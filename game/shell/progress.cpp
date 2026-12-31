// What a saved game has won of the arenas (0x39800, moves 0x35a30, presses 0x2cfd0, picture 0x222f0): where it is, which one, a character, and
// below the arenas in all three events. An arena that is open can be played from here.
#include <cmath>

#include "platform/log.h"
#include "shell/pages.h"

namespace rerun::shell {
namespace {

constexpr float kEighth = 0.78539816f;  // of a turn
constexpr int kWorlds = static_cast<int>(match::kWorlds), kArenas = static_cast<int>(match::kArenasInWorld);

// One of a character's heads between two tubes (0x213e0)
class Heads : public Choice {
public:
    using Choice::Choice;
    void place() override { width = 640, height = 142; }
    void draw(Canvas& canvas, double now) const override {
        const float middle = y + height / 2;
        // The original's tubes begin at the edges of the screen; ours go on to wider ones
        constexpr float kPiece = 54, kFrom = -5;
        for (float at = kFrom + std::floor((canvas.left() - kFrom) / kPiece) * kPiece; at < 320; at += kPiece) {
            if (canvas.left() >= 0 && at < kFrom) continue;
            canvas.picture("charprog-tubing", at, middle - 32, at + 64, middle + 32);
        }
        for (float at = 640 + std::ceil((canvas.right() - 640) / kPiece) * kPiece; at > 320; at -= kPiece) canvas.picture("charprog-tubing", at, middle + 32, at - 64, middle - 32);
        for (const auto& [name, from, size] : {std::tuple{"charprog-tubeend", 158.0f, 64.0f}, std::tuple{"charprog-tankhalf", 192.0f, 128.0f}}) {
            canvas.picture(name, from, middle - size / 2, from + size, middle + size / 2);
            canvas.picture(name, 640 - from, middle - size / 2, 640 - from - size, middle + size / 2);
        }
        const Option* head = Choice::now();
        if (!head) return;
        canvas.turned(head->picture, 320, middle, 64, 64);
        if (!selected) return;
        arrow(canvas, 238.5f, middle, false, more(1), now);
        arrow(canvas, 401.5f, middle, true, more(-1), now);
    }
};

// Three plates with four worlds of three arenas each (0x22080, picture 0x2cb80, moves 0x19b40)
class Arenas : public Item {
public:
    enum class Mark : uint8_t { Won, Open, Locked };

    Arenas(Context& context, float atX, float atY, const Profile& profile, const Choice& heads) : Item(context, "", atX, atY), profile_(profile), heads_(heads) {}
    void place() override { width = 640, height = 175; }

    int event() const { return column_ / kWorlds; }
    size_t world() const { return static_cast<size_t>(column_ % kWorlds); }
    size_t arena() const { return static_cast<size_t>(row_); }
    bool chooseCell(float px, float py) {
        // One extra cell beside each event badge, over the Space column.
        for (int e = 0; e < static_cast<int>(pita::kGameModes); ++e) {
            if (std::abs(py - (y + 24)) < kEach / 2 && std::abs(px - bossX(e)) < kEach / 2) {
                column_ = (e + 1) * kWorlds - 1;
                row_ = kArenas;
                return true;
            }
        }
        const float dy = py - y - 53;
        if (dy < 0 || dy >= kArenas * kEach) return false;
        for (int e = 0; e < static_cast<int>(pita::kGameModes); ++e) {
            const float dx = px - kLeft[e];
            if (dx < 0 || dx >= kWorlds * kEach) continue;
            column_ = e * kWorlds + static_cast<int>(dx / kEach);
            row_ = static_cast<int>(dy / kEach);
            return true;
        }
        return false;
    }
    bool boss() const { return match::isBossBash(world(), arena()); }
    int rows() const { return kArenas + (world() == match::kWorlds - 1); }
    bool last() const { return row_ == rows() - 1; }

    Mark mark(int event, size_t world, size_t arena) const {
        const pita::GameMode mode = kEvents[static_cast<size_t>(event)];
        const Record record = c.state.seen(profile_.record);
        if (!c.lists.arena(world, arena)) return Mark::Locked;
        if (heads_.now() && record.won[static_cast<size_t>(heads_.now()->value)][static_cast<size_t>(mode)] >> arenaBit(world, arena) & 1) return Mark::Won;
        return record.arenaLocked(mode, world, arena) ? Mark::Locked : Mark::Open;
    }
    Mark mark() const { return mark(event(), world(), arena()); }

    void move(size_t, int way) override {
        column_ = (column_ - way * (boss() ? kWorlds : 1) + kColumns) % kColumns;
        c.sounds.play("interfacesidescroll");
    }
    void moveRow(int way) {
        row_ = (row_ - way + rows()) % rows();
        c.sounds.play("interfacesidescroll");
    }
    void draw(Canvas& canvas, double now) const override {
        // The original gives (1, 1) as the direction and does not bring it to length 1, so they are the root of 2 larger
        constexpr float kLonger = 1.4142136f;
        canvas.turned("charprog-muffler", 5, y + 145, 16 * kLonger, 64 * kLonger, {.turn = kEighth});
        canvas.turned("charprog-muffler", 635, y + 145, 16 * kLonger, 64 * kLonger, {.turn = -kEighth});
        if (!heads_.now()) return;
        plate(canvas, now, 0);
        plate(canvas, now, 2);
        canvas.turned("charprog-platesep", 235, y + 100, 32, 16);
        canvas.turned("charprog-platesep", 405, y + 100, -32, 16);
        plate(canvas, now, 1);
    }

private:
    static constexpr float kLeft[]{83, 261, 439}, kEach = 31;
    static constexpr int kColumns = kWorlds * pita::kGameModes;

    static float bossX(int event) { return kLeft[event] + (kWorlds - 0.5f) * kEach; }
    void plate(Canvas& canvas, double now, int event) const {  // 0x2aac0
        constexpr std::array<float, 3> kFrom{14, 192, 628}, kSize{256, 256, -256};
        const auto i = static_cast<size_t>(event);
        canvas.picture(event == 1 ? "charprog-plate-mid" : "charprog-plate", kFrom[i], y + 35, kFrom[i] + kSize[i], y + 163);
        const float left = kLeft[i], top = y + 53;
        canvas.picture("charprog-colorbars", left, top, left + 121, top + 91);
        marks(canvas, now, event, left, top);
        const float middle = kFrom[i] + kSize[i] / 2;
        canvas.turned("hudframe", middle, y + 24, 32, 32);
        const bool chosen = selected && this->event() == event && boss();
        const float half = kEach / 2 * (chosen ? pulse(now) : 1);
        const Mark status = mark(event, 3, 3);
        const auto icon = status == Mark::Locked ? "shelllvlsel-locked" : status == Mark::Won ? "shelllvlsel-icon-sp4gld" : "shelllvlsel-icon-sp4gry";
        canvas.turned(icon, bossX(event), y + 24, half, half, {.colour = chosen ? 0xffffffffu : 0xa0ffffffu});
        const bool dark = selected && this->event() == event && std::lrint(now * 4) & 1;
        canvas.turned(std::string(kEventIcons[i]) + "a", middle, y + 24, 32, 32, {.colour = dark ? 0x80ffffffu : 0xffffffffu});
    }
    void marks(Canvas& canvas, double now, int event, float left, float top) const {  // 0x275c0
        constexpr std::array<const char*, match::kWorlds> kWorld{"ds", "jg", "tr", "sp"};
        constexpr std::array<const char*, 3> kMark{"clear", "unlock", "lock"};
        constexpr float kHalf = kEach/2;
        for (size_t w = 0; w < match::kWorlds; w++)
            for (size_t a = 0; a < match::kArenasInWorld; a++) {
                const Mark m = mark(event, w, a);
                const float mx = left + static_cast<float>(w) * kEach + kHalf, my = top + static_cast<float>(a) * kEach + kHalf;
                const bool chosen = selected && this->event() == event && world() == w && arena() == a;
                const float light = chosen ? pulse(now, 0.1875f, 0.5f, 1.5f) : 1;
                if (!canvas.touching && chosen && !c.state.seen(profile_.record).arenaLocked(kEvents[static_cast<size_t>(event)], w, a)) {
                    canvas.button(Menu::Accept, mx, my, light * 15.2f);
                    continue;
                }
                canvas.turned(std::string("charprog-") + kWorld[w] + kMark[static_cast<size_t>(m)], mx, my, light * kHalf, light * kHalf, {.colour = chosen ? 0xffffffffu : 0x60ffffffu});
            }
    }

    const Profile& profile_;
    const Choice& heads_;
    int column_ = 0, row_ = 0;  // four worlds for each event
};

class Progress : public ListPage {
public:
    Progress(Context& context, bool afterWin) : ListPage(context, "") {
        const Texts& t = c.texts;
        girder.arrows = false;
        storages_ = &choice<Choice>(t[0x5a], 92);
        storages_->nothing = t["no_storage"];
        storages_->fill({{t["hard_disk"], 0}}, 0);
        games_ = &choice<Choice>("", 92 + storages_->height);
        games_->tall = true, games_->nothing = t["no_games"], games_->place();
        heads_ = &choice<Heads>("", 92);
        arenas_ = &add<Arenas>(320.0f, 92 + heads_->height, profile_, *heads_);
        film_ = &add<Button>("", 352.0f, 400.0f);
        film_->centred = true;
        list();
        select(Where);
        if (!afterWin) return;
        for (size_t p = 0; p < kSeats; p++) {
            if (!c.state.characters[p]) continue;
            profile_ = c.state.profiles[p];
            heads(*c.state.characters[p]);
            for (size_t i = 0; i < entries_.size(); i++)
                if (entries_[i].name == profile_.name) games_->set(static_cast<int>(i));
            select(Arena);
            break;
        }
    }
    // Only the current stage is drawn. Earlier and later items occupy the same coordinates.
    void tap(float x, float y) override {
        if (failed_) return press(0, true);
        if (selected() <= Which) {
            if (x >= 490 && x < 630 && y >= 400 && y < 464) return press(0, true);
            const Choice& item = selected() == Where ? *storages_ : *games_;
            if (y < item.y + 10 || y >= item.y + item.height + 10 || x < 160 || x >= 480) return;
            if (x < 195 || x >= 445) return move(0, x < 320 ? 1 : -1, false);
            return press(0, true);
        }
        if (y >= 92 && y < arenas_->y) {
            select(Character);
            if (x >= 204 && x < 436 && (x < 256 || x >= 384)) return move(0, x < 320 ? 1 : -1, false);
            if ((x >= 256 && x < 384) || (x >= 480 && y < 148)) press(0, true);
        } else if (open() && arenas_->chooseCell(x, y)) {
            select(Arena);
            press(0, true);
        } else if (film_->enabled && film_->shown && x >= 192 && x < 448 && y >= 400 && y < 454) {
            select(Film);
            press(0, true);
        }
    }
    void draw(Canvas& canvas, double now) const override;

protected:
    enum Step { Where, Which, Character, Arena, Film };

    void onMove(size_t player, int way, bool vertical) override {
        if (failed_) return;
        if (!vertical) {
            items[static_cast<size_t>(selected())]->move(player, way);
            if (selected() == Character) film();
            return;
        }
        if (selected() == Arena) {
            if (way > 0 || !arenas_->last()) return arenas_->moveRow(way);
            if (!film_->enabled || !film_->shown) return c.sounds.play("interfaceerr");
            c.sounds.play("interfacescroll");
            select(Film);
        } else if (selected() == Film) {
            if (way > 0) select(Arena);
            else c.sounds.play("interfaceerr");
        }
    }
    void onPress(size_t player, bool accept) override {
        if (failed_) {
            failed_ = false;
            return;
        }
        if (!accept) {
            if (selected() == Where) return Page::onPress(player, false);
            select(selected() - 1);
            return c.sounds.play("interfacebackup");
        }
        switch (selected()) {
            case Where:
                if (!storages_->now()) break;
                c.sounds.play("interfaceselect");
                return select(Which);
            case Which: {
                const Choice::Option* game = games_->now();
                if (!game) break;
                c.sounds.play("interfaceselect");
                if (!c.state.load(c.storage, entries_.at(static_cast<size_t>(game->value)).name, profile_)) {
                    failed_ = true;
                    select(Where);
                    break;
                }
                heads(heads_->now() ? heads_->now()->value : 0);
                return select(Character);
            }
            case Character:
                if (!open()) break;
                c.sounds.play("interfaceselect");
                return select(Arena);
            case Arena: return play(player);
            default:
                c.sounds.endMusic();
                c.sounds.play("interfaceselect");
                c.state.film = finale().file;
                return;
        }
        c.sounds.play("interfaceerr");
    }
    void onStep() override { girder.step(c.sounds, age()); }

private:
    template <class T>
    T& choice(std::string_view words, float y) {
        T& item = add<T>(words, 320.0f, y);
        item.mostWidth = 320, item.mostHeight = 240, item.centred = true;
        item.place();
        return item;
    }
    void list() {
        entries_ = c.storage.list();
        std::vector<Choice::Option> games;
        for (size_t i = 0; i < entries_.size(); i++) games.push_back({c.texts.profileName(entries_[i].name), static_cast<int>(i), pictureOf(c, entries_[i])});
        games_->fill(std::move(games), 0);
    }
    void heads(int chosen) {  // 0x2cd60
        std::vector<Choice::Option> all;
        for (size_t id = 0; id < std::min(c.lists.characters.size(), profile_.record.won.size()); id++) {
            const bool locked = c.state.seen(profile_.record).characterLocked(static_cast<match::CharacterId>(id));
            all.push_back({locked ? c.texts[0x6b] : c.lists.characters[id].name, static_cast<int>(id), c.lists.characters[id].head});
        }
        heads_->fill(std::move(all), chosen);
        film();
    }
    void film() {  // 0x22710
        const int id = heads_->now()->value;
        const ListedCharacter& driver = c.lists.characters[static_cast<size_t>(id)];
        film_->shown = driver.finale >= 0;
        film_->enabled = film_->shown && c.state.seen(profile_.record).films >> (6 + id) & 1;
        film_->say(Texts::fill(c.texts["film_finale"], {driver.shortName}));
    }
    const ListedFilm& finale() const { return c.lists.films[static_cast<size_t>(c.lists.characters[static_cast<size_t>(heads_->now()->value)].finale)]; }
    bool open() const { return !c.state.seen(profile_.record).characterLocked(static_cast<match::CharacterId>(heads_->now()->value)); }
    void play(size_t player) {  // 0x27820: this one alone, with the usual rules
        State& s = c.state;
        if (arenas_->mark() == Arenas::Mark::Locked) return c.sounds.play("interfaceerr");
        c.sounds.play("interfaceselect");
        s.profiles = {}, s.stored = {}, s.characters = {};
        s.profiles[player] = profile_, s.stored[player] = true;
        s.characters[player] = static_cast<match::CharacterId>(heads_->now()->value);
        s.settings = profile_.settings, s.difficulty = profile_.difficulty;
        s.event = arenas_->event(), s.world = arenas_->world(), s.arena = arenas_->arena();
        s.usualRules(s.mode());
        go(PageId::Match);
    }
    std::string line(double now, Girder& sign) const;
    static std::string name(const ListedArena* arena) { return arena ? arena->name : ""; }

    std::vector<Storage::Entry> entries_;
    Profile profile_;  // what is looked at; nobody plays with it yet
    Choice *storages_, *games_;
    Heads* heads_;
    Arenas* arenas_;
    Button* film_;
    bool failed_ = false;
};

// 0x24a60; what changes about goes by the time since the last input
std::string Progress::line(double now, Girder& sign) const {
    const Texts& t = c.texts;
    if (failed_) return t["progress_trouble"];
    const double quiet = now - lastInput();
    switch (selected()) {
        case Where: return t[since(now) < 3 ? "progress" : "progress_where"];
        case Which: return t["progress_which"];
        case Character: {
            const long turn = std::lrint(quiet * 5.3333335) & 31;
            if (turn < 10) return heads_->now()->text;
            if (turn < 21) return t["progress_character"];
            const int id = heads_->now()->value;
            if (static_cast<size_t>(id) >= match::kCharacters.size()) return heads_->now()->text;  // it has no weapon to win
            const int weapon = match::kCharacters[static_cast<size_t>(id)].weapon;
            const bool locked = c.state.seen(profile_.record).lockedWeapons >> weapon & 1;
            sign.beside = Girder::Side::Both, sign.icon = "weapon" + std::to_string(weapon) + (locked ? "locked" : "disabled");
            return Texts::fill(t["progress_weapon"], {c.lists.characters[static_cast<size_t>(id)].shortName, t[locked ? "weapon_locked" : "weapon_open"]});
        }
        case Arena: {
            if (arenas_->boss() && !c.lists.arena(3, 3)) return Texts::fill(t["needs_later"], {t["boss_bash"]});
            if (!(std::lrint(quiet * 0.5) & 1)) return name(c.lists.arena(arenas_->world(), arenas_->arena())) + " (" + t[0x2e + arenas_->event()] + ")";
            sign.beside = Girder::Side::Left;
            switch (arenas_->mark()) {
                case Arenas::Mark::Won: sign.icon = "charprog-jgclear"; return t["arena_won"];
                case Arenas::Mark::Open: sign.icon = "charprog-jgunlock"; return t["arena_not_won"];
                case Arenas::Mark::Locked: break;
            }
            sign.icon = "charprog-jglock";
            return t["arena_locked"];
        }
        default: return Texts::fill(t["film_play"], {finale().title});
    }
}

void Progress::draw(Canvas& canvas, double now) const {
    const Texts& t = c.texts;
    canvas.wall();
    if (failed_) {
        canvas.text(Texts::fill(t["load_corrupt"], {games_->now()->text, t["hard_disk"]}), colour::kWhite, 320, 140, {.scale = 1, .centred = true, .shadow = true, .maxWidth = 576});
        drawHint(canvas, now, 440, 400, -1, t["continue"], Pad::A);
    } else if (selected() <= Which) {
        canvas.area(130, 80, 510, 280, colour::kPanel);
        canvas.area(140, 90, 500, 270, colour::kDarkGreen);
        storages_->draw(canvas, now);
        if (selected() == Which) games_->draw(canvas, now);
        if ((selected() == Which ? games_ : storages_)->now()) drawHint(canvas, now, 500, 410, 1, t["select"], Pad::A);
        drawHint(canvas, now, 56, 410, 1, t["back"], Pad::B);
    } else {
        heads_->draw(canvas, now);
        arenas_->draw(canvas, now);
        film_->draw(canvas, now);
        if (selected() == Character && open()) drawHint(canvas, now, 480, 100, 1, t["select"], Pad::A);
        drawHint(canvas, now, 56, 410, 1, t["back"], Pad::B);
    }
    Girder sign = girder;
    const std::string words = line(now, sign);
    sign.draw(canvas, since(now), words);
}

}  // namespace

std::unique_ptr<Page> makeProgress(Context& context, PageId back, bool afterWin) {
    auto page = std::make_unique<Progress>(context, afterWin);
    page->next = page->back = back;
    return page;
}

}  // namespace rerun::shell
