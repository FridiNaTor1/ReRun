// Who plays, with which profile and which character: four places on one page (0x3a0b0, presses 0x385d0, moves 0x382a0, changes
// 0x27090, picture 0x289d0). Which characters are free is the Lineup's business.
#include <algorithm>
#include <cmath>

#include "shell/keyboard.h"
#include "shell/pages.h"

namespace rerun::shell {
namespace {

// In the original's order
enum class Step : uint8_t {
    Join, NoPad, HowToPlay, SaveMenu, LoadWhere, LoadWhich, LoadFailed, Choose, Unused, SaveWhere, NoRoom, Nickname, Write, Overwrite, Icon, SaveNow, Saved, DeleteWhere,
    DeleteWhich, DeleteSure, Deleted, PadGone, Ready,
};
constexpr Step kBack[] = {Step::Join, Step::Join, Step::Join, Step::HowToPlay, Step::SaveMenu, Step::LoadWhere, Step::SaveMenu, Step::HowToPlay, Step::HowToPlay,
                          Step::SaveMenu, Step::SaveWhere, Step::SaveWhere, Step::Nickname, Step::SaveWhere, Step::Nickname, Step::Saved, Step::Choose, Step::SaveMenu,
                          Step::DeleteWhere, Step::SaveMenu, Step::SaveMenu, Step::Join, Step::Choose};

// One player's box is 264 x 196 and draws itself anywhere, at any size; the original's page is four of them
constexpr float kWide = 264, kHigh = 196, kMiddle = kWide / 2, kBadge = 48, kSmall = 0.75f;
constexpr float kHeading = kWide - kBadge;  // to the left of the seat number
struct Spot {
    float left, top, scale;
};
constexpr std::array<Spot, kSeats> kSpots{{{48, 36, 1}, {328, 36, 1}, {48, 248, 1}, {328, 248, 1}}};
constexpr float kWords = kHigh - 40;         // of the two buttons' words, from the top
constexpr double kSaving = 1;                // so long the page says that it saves

// What a box shows of the others and of the page's own state
struct Around {
    size_t pad = 0;
    bool alone = false;                // nobody is on the page yet: back leaves it
    std::string slow;                  // whom all wait for, "2P"; empty: everybody is ready
    std::string profile;
    std::optional<match::CharacterId> character;
};

struct Box {
    explicit Box(Context& context);
    void draw(const Canvas& canvas, double now, const Around& around) const;  // 0, 0 of the canvas is the box's corner

    Context& c;
    Step step = Step::Join;
    std::unique_ptr<Button> play, create, load, fresh, remove, newName;
    std::unique_ptr<Choice> storage, games, nicknames, icons;
    std::vector<Storage::Entry> entries;
    Keyboard keyboard;
    std::vector<Item*> choosing;  // what up and down go through
    Item* chosen = nullptr;
    std::string name;    // of the new game or the one to go
    bool worked = true;  // the last of loading, saving, deleting
    double since = 0;    // since when it saves
    std::optional<match::CharacterId> last;  // chosen before, wanted again

private:
    void drawInside(Canvas& canvas, double now, const Around& around) const;
};

class SignIn : public Page {
public:
    explicit SignIn(Context& context);
    Keyboard* typing(size_t p) override { return places_[p].step == Step::Write ? &places_[p].keyboard : nullptr; }
    void submit(size_t p) override {
        places_[p].name = places_[p].keyboard.name;
        ended(p);
    }
    void tap(float x, float y) override {
        // A single touch screen belongs to the first seat. Other local players have their own pads.
        Box& place = places_[0];
        x = (x - kSpots[0].left) / kSpots[0].scale;
        y = (y - kSpots[0].top) / kSpots[0].scale;
        if (x < 0 || x > kWide || y < 0 || y > kHigh) return;
        if (place.step == Step::Write) {
            if (place.keyboard.tap(x, y) == Keyboard::Act::Done) submit(0);
            return;
        }
        if (y >= kWords && x < kMiddle) return press(0, false);
        if (place.step == Step::DeleteSure || place.step == Step::Overwrite) {
            if (y >= kWords) press(0, true);
            return;
        }
        if (const auto part = panelPart(x, y, false); place.step == Step::Choose && (part == PanelPart::Before || part == PanelPart::Next))
            return move(0, part == PanelPart::Before ? 1 : -1, false);
        for (Item* item : place.choosing) {
            if (y < item->y + 10 || y >= item->y + 10 + item->height) continue;
            choose(place, item);
            if (dynamic_cast<Choice*>(item) && (x < 42 || x > kWide - 42)) return move(0, x < kMiddle ? 1 : -1, false);
            break;
        }
        press(0, true);
    }
    void draw(Canvas& canvas, double now) const override;

protected:
    void onMove(size_t player, int way, bool vertical) override;
    void onPress(size_t player, bool accept) override;
    void onStep() override;

private:
    void change(size_t player, Step to, bool forward);
    void choose(Box& place, Item* item);
    void list(Box& place);
    void ended(size_t player);  // the name is there
    void deletes(size_t player);
    Around around(size_t player) const;
    int active() const;
    std::set<match::CharacterId> locked(size_t p) const;  // by the record of who sits there

    std::vector<Box> places_;
    Lineup lineup_;
};

Box::Box(Context& context) : c(context), keyboard(context) {
    const auto own = [](Item& item) {
        item.centred = true, item.mostWidth = kWide, item.mostHeight = kHigh;
        item.place();
    };
    const auto button = [&](std::string_view words, float down) {
        auto b = std::make_unique<Button>(c, words, kMiddle, down);
        own(*b);
        return b;
    };
    const auto choice = [&](bool tall, std::string_view nothing) {
        auto l = std::make_unique<Choice>(c, "", kMiddle, 52.0f);
        l->tall = tall, l->nothing = nothing;
        own(*l);
        return l;
    };
    play = button(c.texts[0x48], 25), create = button(c.texts[0x49], 69);
    load = button(c.texts["load_existing"], 25), fresh = button(c.texts[0x5d], 69), remove = button(c.texts[0x5f], 113);
    newName = button(c.texts[0x57], 96);
    storage = choice(false, c.texts["no_storage"]);
    storage->fill({{c.texts["hard_disk"], 1}}, 1);
    games = choice(true, c.texts["no_games"]);
    nicknames = choice(false, "");
    nicknames->fill({{c.texts["default_name"], 0}}, 0);
    icons = choice(true, "");
}

SignIn::SignIn(Context& context) : Page(context), lineup_(kSeats, context.lists.characters.size()) {
    who = 1;
    for (size_t p = 0; p < kSeats; p++) {
        Box& place = places_.emplace_back(c);
        list(place);

        lineup_.players[p].locked = locked(p);
        const auto was = c.state.characters[p];
        if (!c.state.pads[p]) change(p, Step::NoPad, true);
        else if (was) {  // back from a match: everybody chooses again, with what they had
            place.last = was;
            change(p, Step::Choose, true);
        }
        if (place.step != Step::Choose) c.state.characters[p].reset();
    }
}

std::set<match::CharacterId> SignIn::locked(size_t p) const {
    std::set<match::CharacterId> out;
    const Record record = c.state.seen(c.state.profiles[p].record);
    for (size_t id = 0; id < c.lists.characters.size(); id++)
        if (const auto one = static_cast<match::CharacterId>(id); record.characterLocked(one)) out.insert(one);
    return out;
}

int SignIn::active() const {
    return static_cast<int>(std::count_if(places_.begin(), places_.end(), [](const Box& p) { return p.step != Step::Join && p.step != Step::NoPad; }));
}

void SignIn::choose(Box& place, Item* item) {
    if (place.chosen) place.chosen->selected = false;
    place.chosen = item;
    if (item) item->selected = true;
}

void SignIn::list(Box& place) {
    place.entries = c.storage.list();
    std::vector<Choice::Option> options;
    for (size_t i = 0; i < place.entries.size(); i++) {
        options.push_back({c.texts.profileName(place.entries[i].name), static_cast<int>(i), pictureOf(c, place.entries[i])});
    }
    const int was = place.games->now() ? place.games->now()->value : 0;
    place.games->fill(std::move(options), was);
}

// 0x27090: `forward`, not on the way back
void SignIn::change(size_t p, Step to, bool forward) {
    Box& place = places_[p];
    LineupPlayer& mine = lineup_.players[p];
    switch (place.step) {
        case Step::Choose:
            place.last = forward ? mine.character : std::nullopt;
            if (!forward) lineup_.leave(p);
            break;
        default: break;
    }
    if (to == Step::Join && !c.state.pads[p]) to = Step::NoPad;
    place.choosing.clear();
    choose(place, nullptr);
    const auto items = [&](std::initializer_list<Item*> all) {
        place.choosing = all;
        choose(place, place.choosing[0]);
    };
    switch (to) {
        case Step::HowToPlay:
            items({place.play.get(), place.create.get()});
            if (!forward) c.state.profiles[p] = {}, c.state.stored[p] = false;
            break;
        case Step::SaveMenu: items({place.load.get(), place.fresh.get(), place.remove.get()}); break;
        case Step::LoadWhere:
        case Step::SaveWhere:
        case Step::DeleteWhere:
            items({place.storage.get()});
            list(place);
            break;
        case Step::LoadWhich:
        case Step::DeleteWhich: items({place.games.get()}); break;
        case Step::Choose:
            mine.locked = locked(p);
            mine.state = LineupPlayer::State::Choosing;
            mine.name = c.state.profiles[p].name;
            mine.character.reset();
            if (!place.last || lineup_.mark(p, *place.last) != Lineup::Mark::Free) lineup_.take(p, {});
            else mine.character = place.last;
            c.state.characters[p] = mine.character;
            break;
        case Step::Nickname: items({place.nicknames.get(), place.newName.get()}); break;
        case Step::Icon: {
            std::vector<Choice::Option> icons;
            for (size_t i = 1; i <= avatars::kAll.size(); i++) icons.push_back({place.name, static_cast<int>(i), avatarPicture(c.lists, static_cast<int64_t>(i))});
            place.icons->fill(std::move(icons), place.icons->now() ? place.icons->now()->value : avatars::kUsual);
            items({place.icons.get()});
            break;
        }
        case Step::Saved: place.since = c.now(); break;
        case Step::PadGone:
        case Step::Join:
        case Step::NoPad:
            lineup_.leave(p);
            place.last.reset();
            c.state.profiles[p] = {}, c.state.stored[p] = false;
            c.state.characters[p].reset();
            break;
        case Step::Ready: mine.state = LineupPlayer::State::Ready; break;
        default: break;
    }
    place.step = to;
}

void SignIn::onMove(size_t p, int way, bool vertical) {
    Box& place = places_[p];
    switch (place.step) {
        case Step::Choose:
            if (vertical) return;
            lineup_.turn(p, way);
            c.state.characters[p] = lineup_.players[p].character;
            c.sounds.play("interfacescroll");
            return;
        default: break;
    }
    if (!vertical) {
        if (place.chosen) place.chosen->move(p, way);
        return;
    }
    if (place.choosing.size() < 2) return;
    const auto at = std::find(place.choosing.begin(), place.choosing.end(), place.chosen) - place.choosing.begin();
    const auto count = static_cast<ptrdiff_t>(place.choosing.size());
    choose(place, place.choosing[static_cast<size_t>((at - way + count) % count)]);
    c.sounds.play("interfacescroll");
}

void SignIn::ended(size_t p) { change(p, c.storage.has(places_[p].name) ? Step::Overwrite : Step::Icon, true); }

void SignIn::deletes(size_t p) {
    Box& place = places_[p];
    place.worked = c.storage.remove(place.name);
    if (place.worked) c.books.forget(place.name);
    else c.sounds.play("interfaceerr");
    list(place);
}

void SignIn::onPress(size_t p, bool accept) {
    Box& place = places_[p];
    if (!accept) {
        if (place.step == Step::Join || place.step == Step::NoPad) {
            if (active()) {
                c.sounds.play("interfaceerr");
                return;
            }
            for (Profile& profile : c.state.profiles) profile = {};
            Page::onPress(p, false);
            return;
        }
        if (place.step == Step::SaveNow || place.step == Step::Saved) return;
        c.sounds.play("interfacebackup");
        change(p, kBack[static_cast<size_t>(place.step)], false);
        return;
    }
    const auto on = [&](Step to) {
        c.sounds.play("interfaceselect");
        change(p, to, true);
    };
    const auto wrong = [&] { c.sounds.play("interfaceerr"); };
    switch (place.step) {
        case Step::Join: on(Step::HowToPlay); break;
        case Step::HowToPlay:
            if (place.chosen == place.create.get()) on(Step::SaveMenu);
            else {
                // The game of "just play" (0x22b50), with a picture of its own
                Profile quick;
                if (!c.storage.load(c.texts.quickSave(), quick)) {
                    if (c.storage.has(c.texts.quickSave())) {
                        wrong();
                        return change(p, Step::LoadFailed, true);
                    }
                    quick.name = c.texts.quickSave();
                    c.storage.save(quick);
                }
                c.state.profiles[p] = quick, c.state.stored[p] = true;
                on(Step::Choose);
            }
            break;
        case Step::SaveMenu: on(place.chosen == place.load.get() ? Step::LoadWhere : place.chosen == place.fresh.get() ? Step::SaveWhere : Step::DeleteWhere); break;
        case Step::LoadWhere: on(Step::LoadWhich); break;
        case Step::LoadWhich: {
            const Choice::Option* game = place.games->now();
            if (!game) break;
            place.name = place.entries[static_cast<size_t>(game->value)].name;
            place.worked = c.storage.load(place.name, c.state.profiles[p]);
            if (!place.worked) {
                c.sounds.play("interfaceerr");
                change(p, Step::LoadFailed, true);
                break;
            }
            c.state.stored[p] = true;
            on(Step::Choose);
            break;
        }
        case Step::LoadFailed:
        case Step::Deleted: on(Step::SaveMenu); break;
        case Step::Choose:
            change(p, Step::Ready, true);
            if (const auto id = lineup_.players[p].character) c.sounds.play(c.lists.characters[*id].call);
            break;
        case Step::SaveWhere: on(Step::Nickname); break;
        case Step::NoRoom: on(Step::SaveWhere); break;
        case Step::Nickname:
            if (place.chosen == place.newName.get()) {
                place.keyboard.open(Keyboard::Field::Profile);
                on(Step::Write);
            } else {
                c.sounds.play("interfaceselect");
                place.name = place.nicknames->now()->text;
                ended(p);
            }
            break;
        case Step::Write:
            break;  // its keyboard takes the hands by itself
        case Step::Overwrite: on(Step::Icon); break;
        case Step::Icon: {
            Profile fresh;
            fresh.name = place.name, fresh.avatar = avatars::valid(place.icons->now()->value);
            if (openByName(fresh.name, fresh.record)) c.sounds.play("interfacecheatfanfare");
            fresh.settings = c.state.settings;
            if (fresh.record.lookLocked(fresh.settings.look)) fresh.settings.look = Look::Cartoon;
            place.worked = c.storage.save(fresh);
            if (place.worked) {
                c.state.profiles[p] = fresh, c.state.stored[p] = true;
            }
            on(Step::Saved);
            break;
        }
        case Step::Saved:
            if (c.now() < place.since + kSaving) break;
            on(place.worked ? Step::Choose : Step::SaveMenu);
            break;
        case Step::DeleteWhere: on(Step::DeleteWhich); break;
        case Step::DeleteWhich: {
            const Choice::Option* game = place.games->now();
            if (!game) {
                wrong();
                break;
            }
            // Not the game that everybody just plays with, and none that somebody has here (0x19990)
            const std::string& name = place.entries[static_cast<size_t>(game->value)].name;
            bool free = name != c.texts.quickSave();
            for (size_t other = 0; other < kSeats; other++) {
                free &= c.state.profiles[other].name != name;
                free &= other == p || places_[other].step != Step::DeleteSure || places_[other].name != name;
            }
            if (!free) {
                wrong();
                break;
            }
            place.name = name;
            on(Step::DeleteSure);
            break;
        }
        case Step::DeleteSure:
            c.sounds.play("interfaceselect");
            deletes(p);
            change(p, Step::Deleted, true);
            break;
        case Step::PadGone: on(Step::Join); break;
        case Step::Ready:
            if (lineup_.allReady() && std::none_of(places_.begin(), places_.end(), [](const Box& q) { return q.step != Step::Ready && q.step != Step::Join && q.step != Step::NoPad; })) {
                // The first occupied seat sets the shared options, regardless of who signed in last.
                for (size_t seat = 0; seat < kSeats; seat++) {
                    if (!c.state.characters[seat]) continue;
                    const Profile& profile = c.state.profiles[seat];
                    c.state.settings = profile.settings;
                    c.state.rules = profile.rules;
                    c.state.difficulty = profile.difficulty;
                    break;
                }
                Page::onPress(p, true);
            }
            break;
        default: wrong(); break;
    }
}

void SignIn::onStep() {
    for (size_t p = 0; p < kSeats; p++) {
        const bool pad = c.state.pads[p];
        const Step step = places_[p].step;
        if (!pad && step == Step::Join) change(p, Step::NoPad, true);
        else if (!pad && step != Step::NoPad && step != Step::PadGone) change(p, Step::PadGone, true);
        else if (pad && step == Step::NoPad) change(p, Step::Join, false);
    }
}

Around SignIn::around(size_t p) const {
    Around out;
    out.pad = p;
    out.alone = !active();
    const auto waiting = std::find_if(places_.begin(), places_.end(), [](const Box& q) { return q.step != Step::Ready && q.step != Step::Join && q.step != Step::NoPad; });
    if (waiting != places_.end()) out.slow = std::to_string(waiting - places_.begin() + 1) + "P";
    out.profile = c.texts.profileName(c.state.profiles[p].name);
    out.character = lineup_.players[p].character;
    return out;
}

void SignIn::draw(Canvas& canvas, double now) const {
    canvas.wall();
    for (size_t p = 0; p < kSeats; p++) {
        Canvas part = canvas.within(kSpots[p].left, kSpots[p].top, kSpots[p].scale);
        part.buttons = {c.state.shownTo[p]};
        places_[p].draw(part, now, around(p));
    }
    drawCharacterFrame(canvas);
}

// A translation may put the button at either end or in the middle.
void prompt(Canvas& canvas, const std::string& line, Argb colour, float y, bool small, float light) {
    canvas.text(line, colour, kMiddle, y, {.scale = 1, .centred = true, .shadow = small, .small = small, .maxWidth = 248, .buttonScale = light});
}
void accept(Canvas& canvas, double now, const std::string& word, float light = 1) { drawHint(canvas, now, kMiddle, kWords, light, word, Pad::A, {.maxWidth = kMiddle - 42}); }
void cancel(Canvas& canvas, double now, const std::string& word, Hint hint = {}) {
    hint.maxWidth = kMiddle - 42, hint.panel = true;
    drawHint(canvas, now, 0, kWords, 1, word, Pad::B, hint);
}

void Box::draw(const Canvas& on, double now, const Around& around) const {
    Canvas canvas = on;
    drawInside(canvas, now, around);
    drawPadNumber(canvas, around.pad);
}

void Box::drawInside(Canvas& canvas, double now, const Around& around) const {
    const Texts& t = c.texts;
    const auto say = [&](std::string_view words, float scale) { canvas.text(words, colour::kWhite, 0, 0, {.scale = scale, .shadow = true, .maxWidth = kHeading}); };
    const auto notice = [&](std::string_view words) {
        // Keep short notices centred. A long name can use the full space beside the badge.
        const float width = std::min(canvas.textSize(words, 1, true)[0], kHeading - 16);
        const float centre = std::min(kMiddle, kHeading - 8 - width / 2);
        canvas.text(words, colour::kWhite, centre, 0, {.scale = 1, .centred = true, .shadow = true, .small = true, .maxWidth = kHeading - 16});
    };
    const auto accept = [&](const std::string& word, float light = 1) { shell::accept(canvas, now, word, light); };
    const auto cancel = [&](const std::string& word) { shell::cancel(canvas, now, word); };
    switch (step) {
        case Step::Join:
        case Step::NoPad: {
            const float top = 74;
            canvas.picture("charsel-marquee", kMiddle - 128, top, kMiddle + 128, top + 64);
            if (step == Step::NoPad) {
                canvas.text(t["no_controller"], colour::kGreen, kMiddle, top + 14, {.scale = 1, .centred = true, .maxWidth = 220});
                break;
            }
            prompt(canvas, t[canvas.touching ? "play" : "join_prompt"], colour::kGreen, top + 14, false, 1);
            if (around.alone) cancel(t["back"]);
            break;
        }
        case Step::HowToPlay:
            play->draw(canvas, now), create->draw(canvas, now);
            cancel(t["back"]);
            break;
        case Step::SaveMenu:
            load->draw(canvas, now), fresh->draw(canvas, now), remove->draw(canvas, now);
            cancel(t["back"]);
            break;
        case Step::LoadWhere:
        case Step::DeleteWhere:
            say(t[step == Step::LoadWhere ? "where_to_load" : "where_to_delete"], kSmall);
            storage->draw(canvas, now);
            accept(t["select"]), cancel(t["back"]);
            break;
        case Step::LoadWhich:
        case Step::DeleteWhich:
            say(t[step == Step::LoadWhich ? "which_to_load" : "which_to_delete"], kSmall);
            games->draw(canvas, now);
            accept(t["select"]), cancel(t["back"]);
            break;
        case Step::LoadFailed:
            say(t["load_failed"], 1);
            accept(t["continue"], -1);
            break;
        case Step::Choose:
        case Step::Ready:
            drawCharacterPanel(canvas, t, now, {around.character ? &c.lists.characters[*around.character] : nullptr, step == Step::Ready, around.profile, t["hard_disk"], around.slow});
            break;
        case Step::SaveWhere: {
            storage->draw(canvas, now);
            say(t["where_to_save"], kSmall);
            accept(t["select"]), cancel(t["back"]);
            break;
        }
        case Step::Nickname:
            nicknames->draw(canvas, now), newName->draw(canvas, now);
            say(t["nickname"], kSmall);
            if (chosen == nicknames.get()) accept(t["select"]);
            cancel(t["back"]);
            break;
        case Step::Write: keyboard.draw(canvas, 0, 0); break;
        case Step::Overwrite:
            say(Texts::fill(t["already_there"], {name, t["hard_disk"]}), 1);
            accept(t["overwrite"]), cancel(t["cancel"]);
            break;
        case Step::Icon:
            icons->draw(canvas, now);
            say(t["which_icon"], kSmall);
            accept(t["select"]), cancel(t["back"]);
            break;
        case Step::Saved:
            if (now < since + kSaving) {
                say(Texts::fill(t["saving"], {name}), 1);
                break;
            }
            say(Texts::fill(t[worked ? "created" : "create_failed"], {name}), 1);
            accept(t["continue"], -1);
            break;
        case Step::DeleteSure:
            notice(Texts::fill(t[0x60], {name}));
            accept(t["delete"]), cancel(t["cancel"]);
            break;
        case Step::Deleted:
            notice(Texts::fill(t[worked ? "deleted" : "delete_failed"], {name}));
            accept(t["continue"], -1);
            break;
        case Step::PadGone: notice(t["reconnect"]); break;
        default: break;
    }
}

}  // namespace

void drawPadNumber(Canvas& canvas, size_t pad) { canvas.picture("charsel-" + std::to_string(pad + 1) + "pon", kWide - kBadge, 0, kWide, kBadge); }

void drawCharacterPanel(Canvas& canvas, const Texts& t, double now, const CharacterPanel& panel) {
    if (!panel.character) return;
    const ListedCharacter& who = *panel.character;
    canvas.picture(who.box, 0, 0, kWide, kHigh, {.colour = panel.ready ? 0x80ffffff : colour::kPicture});
    if (!panel.ready) {
        canvas.text(who.name, colour::kWhite, kMiddle - 26, 0, {.scale = 1, .centred = true, .shadow = true, .small = true, .maxWidth = 160});
        const float half = canvas.textSize(who.name, 1)[1] / 2, light = pulse(now) * 12;
        const std::array<float, 4> part{0.21875f, 0.203125f, 0.765625f, 0.875f};
        canvas.turned("eveset-arrow-on", 12, half, light, light, {.part = part});
        canvas.turned("eveset-arrow-on", kWide - 64, half, -light, light, {.part = part});
        accept(canvas, now, t["select"]), cancel(canvas, now, t["back"]);
        return;
    }
    // Three lines above the prompt, all about the middle. The player number stands beside the first
    constexpr float promptY = kHigh / 2, line = promptY / 3;
    Canvas::Write write{.scale = 1, .centred = true, .shadow = true, .small = true, .maxWidth = 2 * (kHeading - kMiddle)};
    canvas.text(panel.player, colour::kWhite, kMiddle, 0, write);
    write.maxWidth = kWide - 16;
    if (!panel.saves.empty()) canvas.text(panel.saves, colour::kWhite, kMiddle, line, write);
    canvas.text(who.name, colour::kWhite, kMiddle, panel.saves.empty() ? line : 2 * line, write);
    if (!panel.waits.empty()) canvas.text(Texts::fill(t[0x4d], {panel.waits}), colour::kWhite, kMiddle, promptY, write);
    else prompt(canvas, t[canvas.touching ? "continue" : "continue_prompt"], colour::kWhite, promptY, true, pulse(now));
    cancel(canvas, now, t["back"], {.edge = true, .shadow = true});
}

PanelPart panelPart(float x, float y, bool ready) {
    if (y >= kWords && x < kMiddle) return PanelPart::Back;
    if (!ready && y < kWords && (x < 44 || x >= kWide - 88)) return x < kMiddle ? PanelPart::Before : PanelPart::Next;
    return PanelPart::Take;
}

// Beams and screws
void drawCharacterFrame(Canvas& canvas) {
    constexpr std::array<float, 4> kBeam{0.375f, 0.1015625f, 0.640625f, 0.9375f};
    float turn = 0.25f;
    const auto screw = [&](float x, float y) {
        canvas.turned("charsel-screw", x, y, 16, 16, {.turn = -turn});
        turn += 0.5f;
    };
    // Ours: one frame around the four parts. The original has a second one at the edges of the television, which on a wide
    // picture ran on as empty boxes
    constexpr std::array<float, 3> kAcross{39.5f, 320.0f, 600.5f}, kDown{27.5f, 240.0f, 452.5f};
    constexpr float kUp = (kDown[2] - kDown[0]) / 4, kAlong = (kAcross[2] - kAcross[0]) / 5;
    for (const float x : kAcross)
        for (int i = 0; i < 4; i++) canvas.picture("charsel-beam", x - 8.5f, kDown[0] + static_cast<float>(i) * kUp, x + 8.5f, kDown[0] + static_cast<float>(i + 1) * kUp, {.part = kBeam});
    for (const float y : kDown)
        for (int i = 0; i < 5; i++) canvas.turned("charsel-beam", kAcross[0] + (static_cast<float>(i) + 0.5f) * kAlong, y, 8.5f, kAlong / 2, {.part = kBeam, .turn = -1.5707963f});
    for (const float x : kAcross)
        for (const float y : kDown) screw(x, y);
}

std::unique_ptr<Page> makeSignIn(Context& context) {
    auto page = std::make_unique<SignIn>(context);
    page->next = PageId::Event, page->back = PageId::MainMenu;
    return page;
}

}  // namespace rerun::shell
