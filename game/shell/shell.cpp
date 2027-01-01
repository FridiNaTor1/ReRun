#include "shell/shell.h"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <string>

#include "platform/log.h"
#include "shell/devices.h"
#include "shell/keyboard.h"
#include "shell/pages.h"
#include "sim_rate.h"
#include "view/match_view.h"

namespace rerun::shell {
namespace {

constexpr const char *kTheme = "celdamagethemesong", *kLoop = "interfaceloop";
// 0x1945c0: the studio's sign over the demonstration, from 536, 24 to 600, 88. Here it stays in the corner when the picture is wider (ours)
constexpr struct {
    float fromRight = 104, top = 24, wide = 64, high = 64;
} kLogo;
constexpr long kDemo = 60 * kStepsPerSecond;       // `eventTotalDuration` in smallFiles.dat
constexpr long kDemoCloses = kStepsPerSecond / 2;  // 0x1947a0: after a key

}  // namespace

Shell::Shell(const Disc& disc, view::Flat& flat, Storage storage, Sounds& sounds, bool allOpen, std::string_view language)
    : data_(disc.level("rh_piLaunch")), flat_(flat), font_(disc, flat, "CelDamage_16"), small_(disc, flat, "CelDamageS_16"), canvas_(flat, font_, small_, data_), texts_(disc, language.empty() ? "en" : language), sounds_(sounds), storage_(std::move(storage)), books_(storage_.folder()),
      lists_(disc, texts_), context_{texts_, sounds_, storage_, books_, state_, lists_, disc, font_.line() + 1} {
    sounds_.from(data_);
    if (!language.empty()) state_.machine.language = texts_.language();
    spoken_ = texts_.language();
    state_.allOpen = allOpen;
    Profile quick;
    if (storage_.load(texts_.quickSave(), quick)) state_.settings = quick.settings;
    kept_ = wishes();
    if (allOpen) log::print("menus: everything is unlocked in this run (--unlock-all); the profiles keep only what is won");
    open(PageId::Publisher);
}

Shell::~Shell() = default;

std::unique_ptr<Page> Shell::make(PageId page) {
    switch (page) {
        case PageId::Publisher: return makePublisherLogo(context_);
        case PageId::Studio: return makeStudioLogo(context_);
        case PageId::Title:
            sounds_.endEffects(1.5f);
            if (!std::exchange(themePlayed_, true)) sounds_.once(kTheme, kLoop);
            else sounds_.music(kLoop);
            return makeTitle(context_);
        case PageId::MainMenu: return makeMainMenu(context_);
        case PageId::Credits:
            if (auto credits = makeCredits(context_)) {
                sounds_.endMusic();
                sounds_.once(kTheme, kLoop);
                return credits;
            }
            log::print("menus: this copy's program is not the one whose credits can be read");
            at_ = PageId::MainMenu;
            return makeMainMenu(context_);
        case PageId::Films:
            sounds_.endMusic();
            return makeFilms(context_);
        case PageId::SignIn: return makeSignIn(context_);
        case PageId::Event: return makeEvent(context_, before_ == PageId::Arena);
        case PageId::Arena: return makeArena(context_, before_ == PageId::Event || before_ == PageId::Teams ? std::move(page_) : nullptr);
        case PageId::Teams: return makeTeams(context_, before_ == PageId::Arena);
        case PageId::Weapons: return makeWeapons(context_);
        case PageId::EventSettings: return makeEventSettings(context_);
        case PageId::Options:
        case PageId::EventOptions: return makeOptions(context_, page == PageId::EventOptions);
        case PageId::Looks:
        case PageId::EventLooks: return makeLooks(context_, page == PageId::EventLooks);
        case PageId::AdjustScreen:
        case PageId::EventAdjustScreen: return makeAdjustScreen(context_, page == PageId::EventAdjustScreen);
        case PageId::Progress: return makeProgress(context_, PageId::Options, false);
        case PageId::EventProgress: return makeProgress(context_, PageId::EventOptions, false);
        case PageId::ProgressAfterWin: return makeProgress(context_, PageId::Options, true);
        case PageId::Pause:
        case PageId::RestartAsk:
        case PageId::QuitAsk:
        case PageId::PadGone: return makePause(context_, page, pausedBy_);
        case PageId::EndAsk: return makePause(context_, page, -1);
        case PageId::Display: return makeDisplay(context_, optionsFrom_);
        case PageId::Controls: return makeControls(context_, optionsFrom_);
        case PageId::KeyPlaces:
        case PageId::PadPlaces: return makePlaces(context_, page == PageId::PadPlaces);
        case PageId::Awards: return makeAwards(context_, optionsFrom_);
#ifdef RERUN_SESSION_PAGES
        case PageId::Replays: return makeReplays(context_, optionsFrom_);
#endif
        case PageId::PauseOptions: return makePauseOptions(context_);
        case PageId::PadLayout: return makeLayout(context_, before_ == PageId::Controls ? PageId::Controls : PageId::Match);
        default: throw std::logic_error("no such page");
    }
}

void Shell::open(PageId page) {
    if (page == PageId::EventSettings && at_ == page && page_) return again();
    before_ = at_, at_ = page;
    if (page != PageId::PadLayout) state_.layoutOf.reset();
    if (page == PageId::Options || page == PageId::EventOptions || page == PageId::PauseOptions) optionsFrom_ = page;
    if (page == PageId::Progress || page == PageId::EventProgress) fromProgress_ = true;
    if (page == PageId::Arena) fromProgress_ = false;
    if (before_ == PageId::Credits || before_ == PageId::Films) {
        if (before_ == PageId::Credits) sounds_.endMusic();
        sounds_.music(kLoop);
    }
    page_ = make(page);
}

void Shell::speak() {
    const std::string& own = state_.machine.language;
    const std::string wanted = own.empty() ? state_.ability.language : own;
    if (wanted == spoken_) return;
    spoken_ = wanted;
    texts_.select(wanted);
    lists_ = Lists(context_.disc, texts_);
    // Saving reads the current texts on each draw. Keep its pending write and destination.
    if (page_ && at_ != PageId::Saving && page_->result() == Page::Result::None) again();
}

void Shell::again() {
    std::unique_ptr<Page> old = std::move(page_);
    page_ = make(at_);
    page_->takeOver(*old);
}

Shown Shell::shown() const {
    const bool match = away_ && !page_ && !scene_;
    return {{0, static_cast<int>(at_), page_ != nullptr, scene_ != nullptr, filming_, away_.has_value(), static_cast<int>(state_.asked.of)},
            match || (page_ && (at_ == PageId::SignIn || at_ == PageId::Teams))};
}

void Shell::step(const std::array<Hands, kSeats>& hands, bool opening) {
    speak();
    if (departure_) return;
    context_.steps++;
    for (AwardMessages& messages : messages_) messages.step(sounds_, context_.now());
    std::array<Hands, kSeats> old = std::exchange(held_, hands);
    if (filming_) {  // 0x158c0 binds nothing but these
        for (size_t p = 0; p < kSeats; p++) filmSkipped_ |= (hands[p].accept && !old[p].accept) || (hands[p].start && !old[p].start) || hands[p].tap;
        return;
    }
    if (away_ && away_->setup.demo) return watchDemo(hands, old);
    const bool page = page_ != nullptr;
    for (size_t p = 0; p < kSeats; p++) {
        const Hands& now = hands[p];
        state_.pads[p] = now.there;
        // What is held down counts once; a page that ends takes nothing more
        const auto fresh = [&](bool Hands::*key) { return now.*key && !(old[p].*key); };
        if (!page) {  // the match runs: whoever plays in it may stop it
            if (!state_.characters[p] || decidedAt_ || page_) continue;
            if (!now.there) {  // 0x2d250
                sounds_.endEffects(1.5f);
                pausedBy_ = static_cast<int>(p);
                open(PageId::PadGone);
                continue;
            }
            if (opening) continue;
            pausedBy_ = -1;  // the original's bindings: everybody may use the menu (DoStartMenu -1)
            if (fresh(&Hands::start)) {
                sounds_.endEffects(0.25f);
                open(PageId::Pause);
            } else if (fresh(&Hands::help)) {
                sounds_.endEffects(1.5f);
                state_.layoutOf = p;
                open(PageId::PadLayout);
            } else if (fresh(&Hands::radar)) state_.radar[p] = !state_.radar[p];
            else if (fresh(&Hands::view)) state_.profiles[p].view = static_cast<match::CarView>((static_cast<int>(state_.profiles[p].view) + 1) % match::kCarViews);  // kept when the match is left
            continue;
        }
        const auto takes = [&](bool Hands::*key) { return fresh(key) && page_->result() == Page::Result::None; };
        if (at_ == PageId::Publisher || at_ == PageId::Studio) {
            // No hint buttons here. Tap anywhere. Other input must not restart the timer.
            if (now.tap || takes(&Hands::accept) || takes(&Hands::start)) page_->press(p, true);
            continue;
        }
        if (now.tap && page_->result() == Page::Result::None) {
            // The pad hints at the foot of the page are also buttons.
            if (now.y >= 400 && now.y <= 464 && now.x >= 40 && now.x < 182 && at_ != PageId::SignIn) page_->press(p, false);
            else if (now.y >= 400 && now.y <= 464 && now.x >= 440 && now.x < 630 &&
                     (at_ == PageId::Films || at_ == PageId::Weapons || at_ == PageId::Arena || at_ == PageId::Teams)) page_->press(p, true);
            else page_->tap(now.x, now.y);
        }
        if (Keyboard* const keyboard = page_->typing(p)) {
            Hands here = now;
            here.tap = false;
            const auto act = keyboard->step(here, old[p], 0, 0);
            if (act == Keyboard::Act::Done) page_->submit(p);
            else if (act == Keyboard::Act::Leave) page_->press(p, false);
            continue;
        }
        if (takes(&Hands::up)) page_->move(p, 1, true);
        if (takes(&Hands::down)) page_->move(p, -1, true);
        if (takes(&Hands::left)) page_->move(p, 1, false);
        if (takes(&Hands::right)) page_->move(p, -1, false);
        if (takes(&Hands::accept)) page_->press(p, true);
        if (takes(&Hands::back)) page_->press(p, false);
    }
    if (!page) {
        if (scene_) atEnd(hands, old);
        return;
    }
    if (!state_.film.empty()) return showFilm({std::exchange(state_.film, {})}, PageId::None);
    page_->step();
    if (page_->result() == Page::Result::None) return;
    if (away_) boardOver();
    else pageOver();
}

// The buttons of the winner's scene. 0x73e60 binds A and start for going on, X and back for the match once more; in the menus X is another A
void Shell::atEnd(const std::array<Hands, kSeats>& now, const std::array<Hands, kSeats>& old) {
    const auto any = [](const std::array<Hands, kSeats>& all, bool again) {
        return std::any_of(all.begin(), all.end(), [&](const Hands& h) { return again ? h.again : (h.accept || h.start) && !h.again; });
    };
    scene_->hold(any(now, false), any(now, true));
    for (const bool again : {false, true})
        if (any(now, again) && !any(old, again)) scene_->press(again);
    switch (scene_->end()) {
        case WinnersScene::End::None: return;
        case WinnersScene::End::Leave: order_ = Order::Leave; return;
        case WinnersScene::End::Again: break;
    }
    if (away_->setup.demo) return leaveAlone();
    if (!won_) return leave();  // with what the winner has now
    sounds_.endEffects(0);
    sounds_.endMusic();
    save();
    saveFirst(PageId::Match, std::exchange(won_, std::nullopt));
}

void Shell::pageOver() {
    const PageId next = page_->following();
    if (!keepChanges()) return;
    // Once at startup. The studio logo stays during loading and the rest of its original three seconds.
    if (at_ == PageId::Studio && !lists_.films.empty() && !std::exchange(openingShown_, true)) {
        sounds_.endMusic();
        return showFilm({lists_.films.front().file, page_->result() == Page::Result::Accept ? 0.0f : 3.0f}, next);
    }
    if ((next == PageId::Match || next == PageId::Demo) && changed_) return saveFirst(next, std::nullopt);
    if (next == PageId::Match) return leave();
    if (next == PageId::Demo) return leaveAlone();
    if (next == PageId::End) return void(order_ = Order::End);
    if (at_ == PageId::Saving) sounds_.music(kLoop);
    open(next);
}

void Shell::showFilm(FilmWanted film, PageId next) {
    filming_ = true, filmSkipped_ = false;
    film_ = std::move(film), afterFilm_ = next;
}

void Shell::filmOver() {
    filming_ = false;
    if (at_ == PageId::Progress || at_ == PageId::EventProgress || at_ == PageId::ProgressAfterWin) sounds_.music(kLoop);
    if (const PageId next = std::exchange(afterFilm_, PageId::None); next != PageId::None) open(next);
}

void Shell::boardOver() {
    const PageId next = page_->following();
    if (!keepChanges()) return;
    if (at_ == PageId::Saving && next == PageId::Match) return leave();  // the match once more
    if (next != PageId::Match && next != PageId::Restart && next != PageId::Quit) return open(next);
    page_.reset();
    if (next == PageId::Restart) order_ = Order::Restart;
    if (next == PageId::Quit) order_ = Order::Leave;
}

void Shell::pause(int pad) {
    if (!away_ || page_ || decidedAt_ || away_->setup.demo) return;
    pausedBy_ = pad;
    sounds_.endEffects(0.25f);
    open(PageId::Pause);
}

// 0x27b70: what goes into the match
void Shell::leave() {
    Departure out;
    out.world = state_.world, out.arena = state_.arena;
    const ListedArena* arena = lists_.arena(state_.world, state_.arena);
    if (!arena) return open(PageId::Arena);
    out.setup.level = arena->level, out.setup.rules = state_.rules;
    out.setup.set(state_.which());
    out.setup.lockedWeapons = match::NumberSet({state_.locks().lockedWeapons});
    out.lockedWeapons = match::NumberSet({state_.ownLocks().lockedWeapons});
    for (size_t p = 0; p < kSeats; p++) {
        if (!state_.characters[p]) continue;
        const bool first = out.setup.players.empty();
        out.seats.push_back({out.setup.players.size(), static_cast<int>(p)});
        out.setup.players.push_back({state_.profiles[p].name, *state_.characters[p], first ? state_.difficulty : state_.profiles[p].difficulty});
        if (state_.teamsPlay()) out.setup.players.back().team = state_.teams[p], out.setup.players.back().racer = state_.racers[p] && state_.mode() == pita::GameMode::Race;
    }
    if (out.seats.empty()) return open(PageId::SignIn);
    out.setup.opening = true;
    out.setup.viewsOnScreen = static_cast<uint8_t>(out.seats.size());
    sounds_.endEffects(1.5f);
    page_.reset();
    restarted();
    away_ = out, departure_ = std::move(out);
}

// 0x3bb00: the first arena of each world in turn, always the same mode (0x3e160), whatever has been chosen in the menus
void Shell::leaveAlone() {
    Departure out;
    if (!lists_.arena(demoWorld_, 0)) demoWorld_ = 0;
    const ListedArena* arena = lists_.arena(demoWorld_, 0);
    if (!arena) return open(PageId::Title);
    out.world = demoWorld_++;
    out.setup.level = arena->level, out.setup.mode = pita::GameMode{}, out.setup.rules = state_.rules;
    out.setup.rules.computerCars = true, out.setup.rules.weaponsOff = {};
    out.setup.demo = out.setup.opening = true;
    sounds_.endEffects(1.5f);
    page_.reset();
    restarted();
    demoLeft_ = kDemo;
    away_ = out, departure_ = std::move(out);
}

// Any key ends it, and any pad that is plugged in or taken out (0x184830, 0x1f1cf0)
void Shell::watchDemo(const std::array<Hands, kSeats>& now, const std::array<Hands, kSeats>& old) {
    if (scene_) return atEnd(now, old);  // its time stands still, and other buttons count
    demoLeft_--;
    for (size_t p = 0; p < kSeats; p++) {
        if (now[p].there != old[p].there) demoLeft_ = 0;
        if ((now[p].accept && !old[p].accept) || (now[p].back && !old[p].back)) demoLeft_ = std::min(demoLeft_, kDemoCloses);
    }
    if (demoLeft_ <= 0) order_ = Order::Leave;
}

std::optional<float> Shell::demoLeft(float ahead) const {
    if (!away_ || !away_->setup.demo) return std::nullopt;
    return std::max(0.0f, (static_cast<float>(demoLeft_) - ahead) / kStepsPerSecond);
}

std::optional<Departure> Shell::departure() { return std::exchange(departure_, std::nullopt); }

void Shell::restarted() {
    decidedAt_.reset(), scene_.reset(), opened_.clear(), foundLooks_ = 0, won_.reset(), watcher_.reset();
    books_.keep();
    if (away_ && !away_->setup.demo) watcher_.emplace(achievements(), away_->setup, away_->world);
}

void Shell::count(const match::MatchResult& result, std::span<const match::Deed> deeds) {
    if (!watcher_) return;
    const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::vector<const Record*> records(away_->setup.players.size());
    for (const match::Seat& seat : away_->seats)
        if (state_.stored[static_cast<size_t>(seat.pad)]) records[seat.player] = &state_.profiles[static_cast<size_t>(seat.pad)].record;
    bool got = false;
    for (const Gain& gain : watcher_->step(result, deeds, records))
        for (size_t seat = 0; seat < away_->seats.size(); seat++) {  // who plays without a saved game, or elsewhere, has no book
            const auto pad = static_cast<size_t>(away_->seats[seat].pad);
            if (away_->seats[seat].player != gain.player || !state_.stored[pad]) continue;
            const Achievement& a = achievements()[gain.achievement];
            if (!books_.add(state_.profiles[pad].name, a, gain, now)) continue;
            got = true;
            log::print("achievements: %s has %s", state_.profiles[pad].name.c_str(), a.id.c_str());
            if (state_.machine.awardMessages) tell(seat, a);
        }
    if (got) books_.keep();
}

void Shell::tell(size_t seat, const Achievement& a) { messages_.at(seat).add(a); }

void Shell::drawMessages(float ahead, std::span<const view::HudBounds> hud) {
    if (!away_) return;
    const double now = context_.now() + static_cast<double>(ahead) / kStepsPerSecond;
    const float left = canvas_.left(), top = canvas_.top(), wide = canvas_.right() - left, high = canvas_.bottom() - top;
    const bool beside = view::besideEachOther(away_->seats.size(), away_->setup.rules, state_.settings.beside, wide, high);
    for (size_t seat = 0; seat < away_->seats.size(); seat++) {
        const view::Share part = view::shareOf(seat, away_->seats, beside);
        const auto place = awardPlace(part.width * wide, part.height * high, seat < hud.size() ? hud[seat] : view::HudBounds{});
        Canvas own = canvas_.within(left + part.left * wide + place.left, top + part.top * high + place.top, place.scale);
        messages_[seat].draw(own, texts_, now, place.left > 0);
    }
}

void Shell::watch(const match::MatchResult& result, std::span<const match::Deed> deeds, const std::vector<int>& weapons) {
    if (!away_) return;
    // 0x78b30 opens a look at once for who picks it up
    for (size_t i = 0; i < away_->seats.size(); i++) {
        const size_t player = away_->seats[i].player;
        uint32_t& locked = state_.profiles[static_cast<size_t>(away_->seats[i].pad)].record.lockedLooks;
        if (player >= result.looksFound.size()) continue;
        foundLooks_ |= locked & result.looksFound[player];
        locked &= ~uint32_t{result.looksFound[player]};
    }
    if (result.winner && !decidedAt_) decided(result, weapons);
    count(result, deeds);
}

void Shell::decided(const match::MatchResult& result, const std::vector<int>& weapons) {
    decidedAt_ = context_.steps;
    const std::optional<size_t> player = result.standings.at(*result.winner).player;
    if (!player || away_->setup.variant != match::Variant::Usual || !opensThings(state_.mode(), state_.rules, away_->setup.players.front().difficulty)) return;
    for (const match::Seat& seat : away_->seats) {
        if (seat.player != *player) continue;
        const match::CharacterId character = away_->setup.players[*player].character;
        if (state_.stored[static_cast<size_t>(seat.pad)]) won_ = static_cast<size_t>(seat.pad);
        Record& record = state_.profiles[static_cast<size_t>(seat.pad)].record;
        opened_ = win(record, {state_.mode(), away_->world, away_->arena, character, weapons});
        if (!lists_.arena(3, 3)) std::erase_if(opened_, [](const Opened& o) { return o.kind == Opened::Kind::Arena && o.number == kBossBash; });
        for (int look = 0; look < 4; look++)  // the winner gets those of the others too (0x74e18)
            if (foundLooks_ >> look & 1) opened_.push_back({Opened::Kind::Look, look, state_.mode()});
        record.lockedLooks &= ~foundLooks_;
    }
}

void Shell::celebrate(const world::Picture& picture, const LevelData& arena) {
    if (!away_ || !picture.end) return;
    if (!scene_) scene_ = std::make_unique<WinnersScene>(context_, Canvas(flat_, font_, small_, arena), arena, match::Event{away_->setup.mode, away_->setup.variant}, away_->setup.demo, opened_);
    scene_->step(picture);
}

void Shell::music() { sounds_.music(kLoop); }

void Shell::returned() {
    const bool demo = away_ && away_->setup.demo;
    const std::optional<size_t> winner = std::exchange(won_, std::nullopt);
    away_.reset(), page_.reset();
    restarted();
    order_ = Order::None;
    if (demo) return open(PageId::Title);
    const PageId next = fromProgress_ ? PageId::ProgressAfterWin : PageId::SignIn;
    const auto failed = save();  // at once, whatever happens while the page says so
    if (winner || !failed.empty()) return saveFirst(next, winner);
    sounds_.music(kLoop);
    open(next);
}

// 0x27cd0
void Shell::saveFirst(PageId next, std::optional<size_t> player) {
    before_ = at_, at_ = PageId::Saving;
    const bool settings = !player || changed_;
    if (player || next == PageId::Match || next == PageId::Demo) changed_ = false;
    page_ = makeSaving(context_, {settings, player, next, [this] { return save(); }});
}

Shell::Kept Shell::wishes() const {
    Kept out{state_.settings, state_.rules, state_.difficulty, {}, {}};
    for (size_t p = 0; p < kSeats; p++) out.buttons[p] = state_.profiles[p].buttons, out.avatars[p] = state_.profiles[p].avatar;
    return out;
}

bool Shell::keepChanges() {
    const Kept now = wishes();
    switch (at_) {  // who signs in brings settings along; only what these pages change is somebody's wish
        case PageId::EventSettings: case PageId::Weapons: case PageId::Options: case PageId::EventOptions: case PageId::Looks: case PageId::EventLooks:
        case PageId::AdjustScreen: case PageId::EventAdjustScreen: case PageId::PauseOptions: case PageId::Controls: case PageId::Display:
            changed_ |= !away_ && ((at_ != PageId::Controls && at_ != PageId::Display) || now != kept_);
            if (now != kept_ && !save().empty()) {
                // Keep the previous settings until the write succeeds or the player chooses Continue.
                saveFirst(page_->following(), std::nullopt);
                return false;
            }
            break;
        default: break;
    }
    kept_ = now;
    return true;
}

std::string Shell::save() {
    std::string failed;
    // Options can be changed before sign-in. Keep them with Just Playing without touching its progress or match rules.
    if (std::none_of(state_.stored.begin(), state_.stored.end(), [](bool used) { return used; })) {
        if (away_ || state_.settings == kept_.settings) return {};
        Profile quick;
        quick.name = texts_.quickSave();
        if (storage_.has(quick.name) && !storage_.load(texts_.quickSave(), quick)) return texts_.quickSave();
        quick.settings = state_.settings;
        if (quick.record.lookLocked(quick.settings.look)) quick.settings.look = Look::Cartoon;
        return storage_.save(quick) ? std::string{} : quick.name;
    }
    std::array<bool, kSeats> shared{};
    bool first = true;
    for (size_t p = 0; p < kSeats; p++) {
        if (!state_.stored[p] || shared[p]) continue;
        Profile& profile = state_.profiles[p];
        // Two players can both choose Just Playing. Keep both records and write that file only once.
        for (size_t other = p + 1; other < kSeats; other++) {
            Profile& same = state_.profiles[other];
            if (!state_.stored[other] || same.name != profile.name) continue;
            profile.record = together({&profile.record, &same.record});
            shared[other] = true;
        }
        for (size_t other = p + 1; other < kSeats; other++)
            if (state_.stored[other] && state_.profiles[other].name == profile.name) state_.profiles[other].record = profile.record;
        const Look look = profile.settings.look;
        profile.settings = state_.settings, profile.rules = state_.rules;
        if (profile.record.lookLocked(profile.settings.look)) profile.settings.look = look;  // --unlock-all
        if (first) profile.difficulty = state_.difficulty;
        first = false;
        Profile written = profile;
        if (profile.name == texts_.quickSave()) written.buttons.reset();  // everybody's; whoever plays with it next holds something else
        if (storage_.save(written)) continue;
        log::print("menus: cannot save %s", profile.name.c_str());
        if (failed.empty()) failed = profile.name;
    }
    return failed;
}

MenuButtons Shell::buttons(double now) const {
    // Before the characters are chosen nobody belongs to a page yet
    const bool early = at_ == PageId::Title || at_ == PageId::MainMenu || at_ == PageId::Credits || at_ == PageId::Films || at_ == PageId::SignIn || at_ == PageId::EndAsk;
    return buttonsOf(state_, now, page_ ? page_->who : 0, away_ || !early);
}

void Shell::draw(int width, int height, float ahead, std::span<const view::HudBounds> hud) {
    canvas_.size(width, height), canvas_.buttons = buttons(context_.now() + static_cast<double>(ahead) / kStepsPerSecond), canvas_.touching = touch.shown;
    if (const std::optional<float> left = demoLeft(ahead)) {  // 0x1945c0
        // It stands in the view, whose upper edge comes down at the end, and is cut off at the lower one
        const float gone = (1 - view::demonstrationPart(*left).high) / 2 * (canvas_.bottom() - canvas_.top());
        const float top = canvas_.top() + gone + kLogo.top, shown = std::clamp((canvas_.bottom() - gone - top) / kLogo.high, 0.0f, 1.0f);
        const auto layout = context_.disc.layout();
        const char* logo = layout == pita::Layout::HD ? "pilogo" : layout == pita::Layout::Overdrive ? "PILAUNCH\\PILOGO~1.DDS" : "piLaunch\\piLogoSmall.tga";
        if (shown > 0) canvas_.picture(logo, canvas_.right() - kLogo.fromRight, top, canvas_.right() - kLogo.fromRight + kLogo.wide, top + kLogo.high * shown, {.colour = 0x80ffffff, .part = {0, 0, 1, shown}});
    }
    if (!page_ && scene_) scene_->draw(width, height, touch.shown);
    drawMessages(ahead, hud);
    if (!page_) return;
    page_->draw(canvas_, context_.now() + static_cast<double>(ahead) / kStepsPerSecond);
    if (touch.shown && at_ == PageId::PadLayout) touch.draw(flat_, nullptr, nullptr), drawTouchNames(canvas_, texts_, touch);
    // The pause has its own way on, and the score stands where the button would be
    if (touch.shown && at_ != PageId::Pause && at_ != PageId::Title && at_ != PageId::Publisher && at_ != PageId::Studio) drawTouchBack(canvas_, texts_);
}

void Shell::drawLoading(int width, int height, float done) {
    if (away_) drawLoading(width, height, done, away_->world, away_->arena, away_->setup.demo);
}

void Shell::drawLoading(int width, int height, float done, std::string_view level) {
    for (const ListedArena& arena : lists_.arenas)
        if (arena.level == level) return drawLoading(width, height, done, arena.world, arena.place, false);
    drawLoading(width, height, done, 3, 3, false);  // Boss Bash, which this version has not
}

void Shell::drawLoading(int width, int height, float done, size_t world, size_t place, bool demo) {
    canvas_.size(width, height), canvas_.buttons = buttons(context_.now()), canvas_.touching = touch.shown;
    canvas_.background(colour::kBlack);
    // 0x22ab0 uses the full world names. The later discs use the same arena
    // numbers but abbreviate the world and store the picture in a different format.
    constexpr const char* worlds[] = {"Desert", "Jungle", "Transylvania", "Space"};
    constexpr const char* shortNames[] = {"ds", "jg", "tr", "sp"};
    const auto layout = context_.disc.layout();
    // The HD version has the same pictures, sharper. Where it is installed beside another one, those are shown.
    const bool fromHd = layout != pita::Layout::HD && counts(world, place) &&
                        context_.disc.later() && context_.disc.later()->layout() == pita::Layout::HD;
    const bool xbox = layout == pita::Layout::Xbox && !fromHd;
    std::string path = "piLaunch\\loading";
    if (counts(world, place)) {
        path = xbox ? "piLaunch\\loading" : "piLaunch\\load";
        path += xbox ? worlds[world] : shortNames[world];
        path += std::to_string(place + 1);
    }
    const bool boss = match::isBossBash(world, place);
    const bool hd = fromHd || (boss && context_.disc.later() ? context_.disc.later()->layout() : layout) == pita::Layout::HD;
    canvas_.whole(boss ? context_.disc.bossPicture("loadsp4") : path + (xbox ? ".dds" : hd ? ".gtf" : ".psm"));
    const ListedArena* arena = lists_.arena(world, place);
    const std::string words = demo ? texts_["loading_demo"] : Texts::fill(texts_["loading"], {arena ? arena->name : texts_["boss_bash"]});
    if (hd) {
        // HD Europe 0x326b48, constants at 0x326b1c. The title is vertically
        // centred on the band. Canvas::text takes the top of the line.
        constexpr float x = 362.66666f, y = 413.77777f, scale = 1.25f;
        canvas_.area(x, y, x + 238.22223f * std::clamp(done, 0.0f, 1.0f), y + 27.555555f, colour::kGreen);
        canvas_.text(words, colour::kGreen, 160, 52.444447f - canvas_.lineHigh(scale) / 2, {.scale = scale, .maxWidth = 564 - 160});
    } else {
        canvas_.area(338, 384, 338 + 216 * done, 409, colour::kGreen);
        canvas_.text(words, colour::kGreen, 172, 56, {.scale = 1.375f, .maxWidth = 608 - 172});
    }
}

std::vector<int> arenaWeapons(const LevelData& data, std::string_view name, const match::NumberSet& locked) {
    if (data.arenaRewards) {
        std::vector<int> out;
        for (int weapon : *data.arenaRewards)
            if (weapon >= 0 && locked.has(static_cast<size_t>(weapon))) out.push_back(weapon);
        return out;
    }
    std::string file(name);
    for (char& c : file)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    const auto bytes = data.file("rtd\\" + file + ".drl");
    if (!bytes) throw FormatError("there is no level " + std::string(name));
    std::vector<int> out;
    for (const pita::InstanceObject& object : pita::readLevel(*bytes, data.packs()).objects) {
        if (!object.behaviour || object.behaviour->name != "rh_winController") continue;
        for (const pita::Value& value : object.values) {
            if (value.name != "l0_WeaponId0" && value.name != "l0_WeaponId1") continue;
            const int32_t* number = std::get_if<int32_t>(&value.data);  // -1: none
            if (number && *number >= 0 && locked.has(static_cast<size_t>(*number))) out.push_back(*number);
        }
    }
    return out;
}

}  // namespace rerun::shell
