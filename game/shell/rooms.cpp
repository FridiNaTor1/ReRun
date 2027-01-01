#include "shell/rooms.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>

#include "io/text.h"
#include "online/session/timeline.h"
#include "shell/lineup.h"
#include "shell/shell.h"
#include "shell/pages.h"
#include "view/event_texts.h"

namespace rerun::shell {
namespace {

using online::Phase;
using RoomSettings = online::lobby::Settings;
using online::lobby::Member;
using online::lobby::Seat;
using online::lobby::sameArena;
using pita::GameMode;

constexpr float kKeysLeft = 190, kKeysTop = 146, kKeysOverRule = 118, kKeysBesideChat = 200;
constexpr float kKeysWide = 261, kChatLeast = 600, kChatMost = 900;

const Member* local(const online::PageState& state) {
    for (const auto& member : state.room.members)
        if (member.peer == state.self) return &member;
    return nullptr;
}

match::Event eventOf(const RoomSettings& s) { return {s.mode, s.variant}; }

void label(Canvas& canvas, std::string_view text, float x, float y, float width, float size = 0.75f, Argb colour = colour::kWhite) {
    canvas.text(text, colour, x, y - size * 6, {.scale = size, .centred = true, .shadow = true, .small = true, .maxWidth = width});
}

std::string goal(const Texts& t, const RoomSettings& s) {
    const auto& r = s.rules;
    std::string goal = std::to_string(r.goal(s.mode, s.variant));
    if (eventOf(s) == match::Event{GameMode::Flags} && !r.overdrive()) goal = t[r.secondsPerFlag < 0 ? 0x3a : r.secondsPerFlag == 200 ? 0x3b : r.secondsPerFlag == 100 ? 0x3c : 0x3d];
    return r.minutes ? goal + "  " + Texts::fill(t["time_minutes"], {std::to_string(r.minutes)}) : goal;
}

// A green strip in steel from one edge of the screen to the other
void strip(Canvas& canvas, float top, float bottom) {
    canvas.area(canvas.left(), top - 4, canvas.right(), bottom + 4, 0xff393840);
    canvas.area(canvas.left(), top - 3, canvas.right(), bottom + 3, 0xff7d7986);
    canvas.area(canvas.left(), top - 1, canvas.right(), bottom + 1, 0xff393840);
    canvas.area(canvas.left(), top, canvas.right(), bottom, colour::kDarkGreen);
}

// Online every character can be chosen, whatever a profile has unlocked: only the room's own rule is left
std::pair<Lineup, size_t> choices(const Context& c, const online::lobby::State& room, const online::lobby::Seat& seat) {
    const size_t count = std::min<size_t>(room.settings.characters, c.lists.characters.size());
    Lineup lineup(room.players(), count, room.oneOfEach() ? Lineup::oneOfEach : Lineup::anyNumber);
    size_t index = 0, mine = 0;
    for (const auto& member : room.members)
        for (const auto& other : member.seats) {
            if (&other == &seat) mine = index;
            lineup.players[index++].character = other.character;
        }
    return {std::move(lineup), mine};
}

// Everybody else at a machine has the account's name and the number of the pad.
std::string seatName(const std::string& account, size_t pad) { return pad ? account + " " + std::to_string(pad + 1) : account; }

}  // namespace

Rooms::Rooms(Context& context, online::Service* service, Directory* directory)
    : c(context), direct_(service), directory_(directory), page_(this->service() ? Page::Room : Page::Browser), keyboard_(c) {
    if (directory_) linked_.emplace(c, *directory_);
    if (page_ == Page::Browser && directory_) {
        if (directory_->signIn && directory_->user.empty()) {
            page_ = Page::Account;
            if (directory_->resume) directory_->resume();
        } else directory_->refresh();
    }
    if (this->service()) arrange(this->service()->state());
}

Shown Rooms::shown() const {
    const auto* online = service();
    const auto phase = online ? online->state().phase : Phase::Joining;
    const bool room = online && page_ == Page::Room && !leaving_;
    return {{1, static_cast<int>(page_), creating_, leaving_, online != nullptr, static_cast<int>(phase), page_ == Page::Setup && setup_ ? static_cast<int>(setup_->page()) : 0},
            room && (phase == Phase::Lobby || phase == Phase::Waiting || phase == Phase::Playing)};
}

bool Rooms::typing() const {
    return page_ == Page::Chat || page_ == Page::Key || page_ == Page::Name || page_ == Page::Password;
}

bool Rooms::typeEvent(const SDL_Event& event) {
    if (!typing()) return false;
    if (page_ == Page::Chat) {  // the board beside the keys
        if (event.type == SDL_MOUSEWHEEL) return talk_.scroll(3 * event.wheel.y), true;
        const auto key = event.type == SDL_KEYDOWN ? event.key.keysym.scancode : SDL_SCANCODE_UNKNOWN;
        if (key == SDL_SCANCODE_PAGEUP || key == SDL_SCANCODE_PAGEDOWN) return talk_.page(key == SDL_SCANCODE_PAGEUP ? 1 : -1), true;
    }
    const auto action = keyboard_.event(event);
    if (action == Keyboard::Edit::Submit) wrote(Keyboard::Act::Done);
    return action != Keyboard::Edit::Ignore;
}

void Rooms::loaded() {
    watcher_.reset();
    const auto here = pads();
    for (size_t i = 0; i < here.size() && i < service()->state().local.size(); ++i) {
        const auto character = service()->state().setup.players[service()->state().local[i]].character;
        Profile* mine = here[i] ? nullptr : profile();
        Profile& p = mine ? *mine : c.state.profiles[here[i]];
        if (p.driver == character) continue;
        p.driver = character;
        if (mine) linked_->changed();
        else if (!p.name.empty()) c.storage.save(p);
    }
    if (!profile() || service()->state().local.empty()) return;
    const auto& setup = service()->state().setup;
    for (const auto& arena : c.lists.arenas) {
        if (!sameArena(arena.level, setup.level)) continue;
        watcher_.emplace(achievements(), setup, arena.world);
        break;
    }
}

void Rooms::progress() {
    if (linked_) linked_->step(true);
    Profile* mine = profile();
    if (!mine || !service() || !service()->timeline() || service()->state().local.empty()) {
        watcher_.reset();
        return;
    }
    const auto& state = service()->state();
    if (!watcher_ || (state.phase != Phase::Playing && state.phase != Phase::Results)) return;
    const auto& timeline = *service()->timeline();
    const auto& result = timeline.result();
    if (state.phase == Phase::Results && !result.over) {
        // Only the host's scoreboard arrived. Do not process the last
        // local frame's deeds again while viewing it.
        watcher_.reset();
        return;
    }
    const size_t player = state.local.front();
    // Everything is open online, and nothing there opens what the profile
    // still has to win by itself. Only the book of achievements goes on.
    std::vector<const Record*> records(state.setup.players.size());
    records[player] = &mine->record;
    for (const auto& gain : watcher_->step(result, timeline.deeds(), records)) {
        if (gain.player != player) continue;
        c.books.add(mine->name, achievements().at(gain.achievement), gain, Linked::today());
        linked_->changed();
    }
    if (result.over) watcher_.reset();
}

bool Rooms::loading() const {
    return service() && service()->state().phase == Phase::Loading && !service()->timeline() && loadError_.empty();
}

bool Rooms::playing() const {
    if (!service() || leaving_) return false;
    const auto phase = service()->state().phase;
    return phase == Phase::Playing || phase == Phase::Watching;
}

std::string arenaName(const Texts& texts, const Lists& lists, std::string_view level) {
    for (const auto& a : lists.arenas)
        if (sameArena(a.level, level)) return a.name;
    if (sameArena("rh_sp4_arena", level)) return texts["boss_bash"];
    return std::string(level);
}

std::string Rooms::arena(std::string_view level) const { return arenaName(c.texts, c.lists, level); }

const std::string& Rooms::area(unsigned series) const { return c.texts[146 + static_cast<int>(series)]; }

std::string Rooms::place(const RoomSettings& s, const online::lobby::State* room) const {
    if (!s.series) return arena(s.arena);
    if (!room || !room->running) return c.texts["tournament"] + "  " + area(s.series);
    if (room->round == online::lobby::kDecider) return c.texts["tournament"] + "  " + arena(s.arena);
    return c.texts["tournament"] + " " + std::to_string(room->round + 1) + "/" + std::to_string(online::lobby::kRounds) + "  " + arena(s.arena);
}

bool Rooms::celebrating() const {
    if (!service() || leaving_ || service()->state().phase != Phase::Results) return false;
    const auto* timeline = service()->timeline();
    return timeline && timeline->result().over && timeline->picture().end;
}

void Rooms::celebrate(const std::function<Canvas()>& canvas, const LevelData& data) {
    if (!celebrating()) return;
    const auto& state = service()->state();
    const auto& setup = state.setup;
    if (!scene_) scene_ = std::make_unique<WinnersScene>(c, canvas(), data, match::Event{setup.mode, setup.variant}, false, std::vector<Opened>{});
    Together all;
    for (const auto& row : state.result.standings) {
        const bool plays = row.player && *row.player < setup.players.size();
        all.names.push_back(plays ? setup.players[*row.player].name : std::string());
        all.mine.push_back(plays && std::ranges::find(state.local, *row.player) != state.local.end());
    }
    all.tournament = state.room.settings.series || state.table.levels();
    if (all.tournament) {
        all.table = state.table, all.entrants = state.entrants;
        all.champion = state.champion.has_value(), all.goesOn = state.goesOn;
        all.seconds = static_cast<float>(state.nextMs) / 1000;
        if (state.goesOn) all.next = arena(online::lobby::levelOf(state.room, static_cast<uint8_t>(state.table.levels())).arena);
    }
    scene_->tell(std::move(all));
    scene_->step(service()->timeline()->picture());
    if (scene_->atTable()) service()->showTable();
}

std::vector<size_t> Rooms::pads() const {
    std::vector<size_t> out;
    if (!service()) return out;
    const auto& state = service()->state();
    const Member* me = local(state);
    if (!me) return out;
    // The seats of a running match are those of its start.
    std::vector<std::string> names;
    if (state.local.empty()) for (const auto& seat : me->seats) names.push_back(seat.name);
    else for (const size_t player : state.local) names.push_back(state.setup.players[player].name);
    for (size_t i = 0; i < names.size(); ++i) {
        size_t pad = i;
        for (size_t p = 1; p < kSeats; ++p)
            if (names[i] == seatName(me->account, p)) pad = p;
        out.push_back(pad);
    }
    return out;
}

bool Rooms::canSit(size_t pad) const {
    const auto& state = service()->state();
    if (!pad || state.phase != Phase::Lobby || state.room.players() >= state.room.settings.capacity) return false;
    const auto taken = pads();
    return !taken.empty() && std::ranges::find(taken, pad) == taken.end();
}

bool Rooms::sit(size_t pad, bool there) {
    const Member* me = local(service()->state());
    if (!me || !pad) return false;
    std::vector<std::string> names;
    size_t at = 0;
    const auto taken = pads();
    for (size_t i = 0; i < me->seats.size(); ++i) {
        if (taken[i] < pad) at = names.size() + 1;
        if (taken[i] != pad) names.push_back(me->seats[i].name);
    }
    if (there) names.insert(names.begin() + static_cast<ptrdiff_t>(at), seatName(me->account, pad));
    return service()->seats(names);
}

std::string Rooms::lacking() const {
    if (creating_ && directory_)
        for (const auto& mate : directory_->company.mates)
            if (mate.content == "xbox") return mate.name;
    if (creating_ || !service()) return {};
    for (const auto& member : service()->state().room.members)
        if (member.content == "xbox") return member.account;
    return {};
}

std::string unsuited(const Context& c, const Directory& d, const online::spy::Listing& g) {
    const auto& t = c.texts;
    const auto& party = d.company;
    if (party.follows()) return Texts::fill(t["party_picks"], {party.mates.front().name});
    if (!g.versionMatches(d.defaults.version)) return t["spy_version"];
    if (g.sameEditionOnly && g.edition != d.edition) return t["spy_edition"];
    const auto phone = [&](bool is) { return is && (!g.phones || g.capacity > online::lobby::kPhoneLimit); };
    if (phone(d.phone)) return Texts::fill(t["online_phone"], {std::to_string(online::lobby::kPhoneLimit)});
    if (!g.original() && !c.disc.hasLaterWeapons()) {
        std::string missing = t["boss_bash"];
        for (const auto& w : c.lists.weapons)
            if (w.later) missing += ", " + w.name;
        return Texts::fill(t["needs_later"], {missing});
    }
    if (g.players >= g.capacity) return t["online_full"];
    for (const auto& mate : party.mates)
        if (mate.known && (!g.versionMatches(mate.version) || (g.sameEditionOnly && g.edition != mate.edition) || phone(mate.phone) || !online::lobby::covers(mate.content, g.content)))
            return Texts::fill(t["party_cannot_come"], {mate.name});
    if (g.players + party.mates.size() > g.capacity) return t["party_places"];
    return {};
}

const Profile& Rooms::player(size_t pad) {
    const Profile* mine = pad ? nullptr : profile();
    return mine ? *mine : c.state.profiles[pad];
}

void Rooms::seated() {
    const auto& state = service()->state();
    const Member* me = local(state);
    if (state.phase != Phase::Lobby || !me) return;
    const auto here = pads();
    std::vector<std::string> names;
    std::vector<uint8_t> pictures;
    bool same = true;
    for (size_t i = 0; i < me->seats.size(); ++i) {
        names.push_back(me->seats[i].name);
        pictures.push_back(avatars::valid(player(here[i]).avatar));
        same = same && pictures.back() == me->seats[i].avatar;
    }
    // Somebody may be on the way already. Ask again after a while.
    if (!same && c.steps >= asked_) {
        asked_ = c.steps + 60;
        if (service()->seats(names, pictures)) return;
    }
    for (size_t i = 0; i < me->seats.size(); ++i) {
        if (me->seats[i].character) continue;
        auto [lineup, mine] = choices(c, state.room, me->seats[i]);
        if (lineup.take(mine, player(here[i]).driver)) service()->choose(static_cast<uint8_t>(i), *lineup.players[mine].character, 0, false);
        return;  // the state is another one now
    }
}

void Rooms::countdown() {
    const auto& state = service()->state();
    const int seconds = state.phase == Phase::Lobby ? (state.room.countdown + 999) / 1000 : 0;
    // The match counts without a sound, so these are the keys of the menus
    if (seconds && seconds != ticked_) c.sounds.play(seconds > 3 ? "interfacetypescroll" : "interfacetypereturn");
    ticked_ = seconds;
    if (state.due) service()->start(static_cast<uint32_t>(c.steps) | 1u);
}

void Rooms::driver(size_t slot, int x, bool ready) {
    const auto& state = service()->state();
    const Member* me = local(state);
    if (!me || slot >= me->seats.size()) return;
    const auto& seat = me->seats[slot];
    if (x && seat.ready) return;
    auto [lineup, mine] = choices(c, state.room, seat);
    auto& player = lineup.players[mine];
    const bool picked = x ? lineup.turn(mine, -x) : lineup.take(mine, seat.character);
    if (!picked || !service()->choose(static_cast<uint8_t>(slot), *player.character, seat.look, ready)) return c.sounds.play("interfaceerr");
    c.sounds.play(ready ? c.lists.characters[*player.character].call : "interfacescroll");
}

const online::lobby::Seat* Rooms::seatOf(size_t pad) const {
    const Member* me = local(service()->state());
    const auto here = pads();
    const auto at = static_cast<size_t>(std::ranges::find(here, pad) - here.begin());
    return me && at < here.size() && at < me->seats.size() ? &me->seats[at] : nullptr;
}

// As the sign-in page names whom all wait for. The host comes first, whose ready starts the seconds
std::string Rooms::waitsFor(const online::PageState& state) const {
    std::string host, other, leader;
    for (const auto& member : state.room.members) {
        if (member.peer == state.host && !member.seats.empty()) leader = member.seats.front().name;
        if (member.waiting) continue;
        for (const auto& seat : member.seats)
            if (std::string& name = member.peer == state.host ? host : other; !seat.ready && name.empty()) name = seat.name;
    }
    return !host.empty() ? host : !other.empty() ? other : leader;
}

void Rooms::request() {
    if (!directory_ || directory_->busy) return;
    if (joining_) directory_->join(*joining_, std::move(password_));
    else {
        if (!setup_->settings().password) password_.clear();
        directory_->host(setup_->settings(), std::move(password_));
    }
    joining_.reset();
    password_.clear();
    page_ = Page::Browser;
}

RoomSetup::Limits Rooms::limits() const {
    RoomSetup::Limits out;
    out.creating = creating_, out.editable = creating_ || service()->state().hosting();
    bool phone = false;
    if (creating_) {
        const auto& mates = directory_->company.mates;
        out.least = std::max(1, static_cast<int>(mates.size()));
        phone = directory_->phone || std::ranges::find(mates, true, &online::spy::Mate::phone) != mates.end();
    } else {
        const auto& room = service()->state().room;
        out.least = std::max(1, static_cast<int>(room.players()));
        phone = std::ranges::find(room.members, true, &Member::phone) != room.members.end();
    }
    if (phone) out.most = static_cast<int>(online::lobby::kPhoneLimit);
    out.lacks = lacking();
    return out;
}

void Rooms::setUp(const RoomSettings& settings) {
    std::array<std::optional<match::CharacterId>, kSeats> drivers;
    if (const Member* me = creating_ ? nullptr : local(service()->state()))
        for (size_t i = 0; i < std::min(me->seats.size(), kSeats); i++) drivers[i] = me->seats[i].character;
    else drivers[0] = player(0).driver;
    setup_ = std::make_unique<RoomSetup>(c, settings, limits(), drivers);
    page_ = Page::Setup;
}

void Rooms::setting(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    setup_->limit(limits());
    if (!creating_ && !service()->state().hosting()) setup_->follow(service()->state().room.settings);
    switch (setup_->step(hands, before)) {
        case RoomSetup::Ask::None: break;
        case RoomSetup::Ask::Leave:
            password_.clear();
            page_ = creating_ ? Page::Browser : Page::Room;
            break;
        case RoomSetup::Ask::Password:
            write(Page::Key);
            break;
        case RoomSetup::Ask::Apply:
            if (creating_) return request();
            if (service()->configure(setup_->settings())) page_ = Page::Room;
            else c.sounds.play("interfaceerr");
            break;
    }
}

bool Rooms::games(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    if (!games_) games_ = std::make_unique<GamesPage>(c, *directory_);
    switch (games_->step(hands, before)) {
        case GamesPage::Ask::None: break;
        case GamesPage::Ask::Leave: return !directory_->busy;
        case GamesPage::Ask::Host: host(); break;
        case GamesPage::Ask::Join: join(online::spy::Listing(*games_->chosen())); break;
        case GamesPage::Ask::Friends: directory_->friendsWanted = true; break;
        case GamesPage::Ask::Account: own_.reset(), page_ = Page::Own; break;
        case GamesPage::Ask::Refresh: directory_->refresh(); break;
        case GamesPage::Ask::Discord: showDiscord(); break;
    }
    return false;
}

void Rooms::host() {
    const auto& party = directory_->company;
    RoomSettings wanted = directory_->defaults;
    // With places for the whole party, and nothing that somebody in it lacks
    wanted.capacity = std::max(wanted.capacity, static_cast<uint8_t>(party.mates.size()));
    if (std::ranges::find(party.mates, "xbox", &online::spy::Mate::content) != party.mates.end()) wanted.content = "xbox";
    if (directory_->phone) wanted.capacity = std::min<uint8_t>(wanted.capacity, online::lobby::kPhoneLimit);
    wanted.password = false;
    wanted.unique = wanted.capacity <= online::lobby::kUniqueLimit;
    password_.clear();
    creating_ = true;
    setUp(wanted);
}

void Rooms::join(const online::spy::Listing& game) {
    joining_ = game;
    if (joining_->password) write(Page::Key);
    else request();
}

void Rooms::write(Page page) {
    using Field = Keyboard::Field;
    page_ = page;
    if (page == Page::Chat) talk_.newest(), scrolled_ = 0;
    keyboard_.open(page == Page::Chat ? Field::Chat : page == Page::Key ? Field::RoomPassword : page == Page::Password ? Field::Password : createAccount_ ? Field::NewName : Field::Name);
}

void Rooms::wrote(Keyboard::Act act) {
    if (act == Keyboard::Act::None) return;
    const bool done = act == Keyboard::Act::Done;
    const std::string words = std::move(keyboard_.name);
    keyboard_.name.clear();
    switch (page_) {
        case Page::Name:
            if (!done) page_ = Page::Account;
            else name_ = words, write(Page::Password);
            break;
        case Page::Password:
            page_ = Page::Account;
            if (done) directory_->signIn(name_, words, createAccount_, signInPage().stays());
            break;
        case Page::Chat:
            if (done && !service()->say(words)) keyboard_.name = words, c.sounds.play("interfaceerr");
            else page_ = Page::Room;
            break;
        case Page::Key:
            if (!done) page_ = joining_ ? Page::Browser : Page::Setup, joining_.reset();
            else if (password_ = words; joining_) request();
            else setup_->password(true), page_ = Page::Setup;
            break;
        default: break;
    }
}

void Rooms::input(size_t pad, int x, int y, bool accept, bool back, bool start, bool again) {
    const auto& state = service()->state();
    if (state.phase == Phase::Results && accept) {
        if (celebrating() && scene_) scene_->press(false);
        else service()->back();
    } else if (state.phase == Phase::Waiting && accept && !again) {
        service()->watch();
    } else if (state.phase == Phase::Watching && back) {
        service()->back();
    } else if (state.phase == Phase::Lobby || state.phase == Phase::Waiting) {
        // Another pad takes a seat before it can choose. The first one's Back leaves the room.
        const auto seated = pads();
        const auto at = std::ranges::find(seated, pad);
        if (at == seated.end()) {
            if ((accept || start) && (!canSit(pad) || !sit(pad, true))) c.sounds.play("interfaceerr");
            return;
        }
        const size_t slot = static_cast<size_t>(at - seated.begin());
        const auto* seat = seatOf(pad);
        if (back) {
            const bool done = state.phase == Phase::Lobby && (seat && seat->ready ? service()->choose(static_cast<uint8_t>(slot), *seat->character, seat->look, false) : sit(pad, false));
            return c.sounds.play(done ? "interfacebackup" : "interfaceerr");
        }
        if (again) write(Page::Chat);
        else if (y) {
            creating_ = false;
            setUp(state.room.settings);
        } else if (state.phase == Phase::Lobby) {
            // Whoever is ready waits, and Back takes the choice back
            if ((accept || start || x) && !(seat && seat->ready)) driver(slot, x, accept || start);
        }
    }
}

bool Rooms::step(const std::array<Hands, kSeats>& hands) {
    ++c.steps;
    girder_.step(c.sounds, c.now());
    progress();
    if (directory_ && directory_->signIn) {
        if (directory_->user.empty() && page_ != Page::Account && page_ != Page::Name && page_ != Page::Password && page_ != Page::Discord && page_ != Page::Outdated) {
            page_ = Page::Account;
            signIn_.reset(), own_.reset();
            password_.clear();
            leaving_ = creating_ = false;
            joining_.reset();
            boxes_.clear(), talk_.clear();
        } else if (!directory_->user.empty() && page_ == Page::Account) {
            page_ = Page::Browser;
        }
    }
    if (directory_) {
        const bool plays = service() && service()->state().phase == Phase::Playing;
        if (directory_->readNews) directory_->readNews(plays);
        if (!plays) noted_ = {};
        else if (!service()->skipVote()) noted_.step(c.texts, directory_->news, c.now());  // the vote about the opening has the same place
        // Nobody signs in with this version. Whoever is signed in stays so
        if (directory_->signIn && !service()) {
            const bool old = outdated(directory_->news) && directory_->user.empty() && !directory_->busy;
            if (old && page_ != Page::Outdated) page_ = Page::Outdated;
            else if (!old && page_ == Page::Outdated) page_ = Page::Account;
        }
    }
    if (page_ == Page::Own && directory_->lookUp) directory_->lookUp();
    if (service()) {
        const auto phase = service()->state().phase;
        talk_.hear(service()->state().room.chat);
        if (phase != Phase::Playing && phase != Phase::Results) leaving_ = false;
        if (phase != Phase::Results) scene_.reset();
        else if (scene_ && scene_->end() != WinnersScene::End::None) service()->back();
        if (phase != Phase::Loading) loadError_.clear();
        seated();
        countdown();
        if (phase == Phase::Lobby || phase == Phase::Waiting || phase == Phase::Results) arrange(service()->state());
        if (creating_ || page_ == Page::Browser || page_ == Page::Discord || (phase != Phase::Lobby && phase != Phase::Waiting)) {
            page_ = Page::Room;
            creating_ = false;
        }
    } else if (scene_.reset(); !directory_) return true;
    else if (page_ == Page::Room || page_ == Page::Chat || (!creating_ && page_ == Page::Setup)) {
        page_ = Page::Browser;
        leaving_ = false;
        boxes_.clear(), talk_.clear();
    }
    if (page_ == Page::Account && directory_->lost && !directory_->busy) {
        // The connection is tried again as long as the page is open
        if (!tryAgain_) tryAgain_ = c.now() + 15;
        else if (c.now() >= tryAgain_) tryAgain_ = 0, directory_->resume();
    } else tryAgain_ = 0;
    const auto before = std::exchange(last_, hands);
    if (page_ == Page::Account) games_.reset();
    if (page_ == Page::Browser) {
        return games(hands, before);
    }
    if (page_ == Page::Account) return signIn(hands, before);
    if (page_ == Page::Own) return own(hands, before), false;
    if (page_ == Page::Outdated) {
        const auto leaves = [](const Hands& h) { return h.back || h.accept || h.start || h.tap; };
        for (size_t i = 0; i < hands.size(); i++)
            if (leaves(hands[i]) && !leaves(before[i])) return c.sounds.play("interfacebackup"), true;
        return false;
    }
    if (page_ == Page::Discord) {
        if (discord_->step(hands, before)) page_ = before_;
        return false;
    }
    if (page_ == Page::Setup) {
        setting(hands, before);
        return false;
    }
    if (page_ != Page::Key) setup_.reset();
    if (typing()) {
        if (page_ == Page::Chat) scrollChat(hands);
        for (size_t i = 0; i < hands.size() && typing(); i++) {
            if (page_ == Page::Chat && ((hands[i].tap && talk_.tap(hands[i].x, hands[i].y)) || hands[i].swipe)) continue;
            wrote(keyboard_.step(hands[i], before[i], keysLeft(), keysTop()));
        }
        return false;
    }
    for (size_t i = 0; i < hands.size(); i++) {
        Hands h = hands[i];
        // The lobby has no Back in the corner: a panel or the line with the settings is there
        if (h.corner && page_ == Page::Room && !leaving_ && service() && (service()->state().phase == Phase::Lobby || service()->state().phase == Phase::Waiting || service()->state().phase == Phase::Results))
            h.back = false, h.tap = service()->state().phase != Phase::Results;
        const auto fresh = [&](bool Hands::*key) { return h.*key && !(before[i].*key); };
        int x = int(fresh(&Hands::right)) - int(fresh(&Hands::left));
        int y = int(fresh(&Hands::down)) - int(fresh(&Hands::up));
        bool accept = fresh(&Hands::accept), back = fresh(&Hands::back), start = fresh(&Hands::start), again = fresh(&Hands::again);
        if (service() && service()->state().phase == Phase::Playing && !leaving_) {
            if (fresh(&Hands::radar)) c.state.radar[i] = !c.state.radar[i];
            if (start) {
                leaving_ = true;
                return false;
            }
            continue;
        }
        if (celebrating() && scene_) {
            if (h.tap) accept = true;
            scene_->hold(h.accept, false);
            // Nobody leaves a tournament by a button too many
            if (start || back) {
                leaving_ = true;
                return false;
            }
            if (accept) input(i, 0, 0, true, false, false, false);
            continue;
        }
        if (service() && service()->state().phase == Phase::Watching && start) back = true;
        if (h.tap) {
            if (page_ == Page::Room && !leaving_ &&
                (service()->state().phase == Phase::Lobby || service()->state().phase == Phase::Waiting)) {
                const bool lobby = service()->state().phase == Phase::Lobby;
                const Seat* seat = seatOf(i);
                if (h.y < 36) y = 1;
                else if (h.y > 445) {
                    if (lobby ? h.x < 310 : h.x < 245 && h.x >= 150) again = true;
                    else if (lobby || (h.x < 365 && h.x >= 150)) y = 1;
                    else (h.x < 150 ? back : accept) = true;
                } else if (lobby && seat) {
                    const auto here = pads();
                    const auto mine = boxes_.find({service()->state().self, static_cast<size_t>(std::ranges::find(here, i) - here.begin())});
                    if (mine == boxes_.end()) continue;
                    const Box& box = mine->second.to;
                    if (h.x < box.x || h.x >= box.x + box.w || h.y < box.y || h.y >= box.y + box.h) continue;
                    const float size = std::min(box.w / 264, box.h / 196);
                    switch (panelPart((h.x - box.x - box.w / 2) / size + 132, (h.y - box.y - box.h) / size + 196, seat->ready)) {
                        case PanelPart::Back: back = true; break;
                        case PanelPart::Before: x = -1; break;
                        case PanelPart::Next: x = 1; break;
                        case PanelPart::Take: accept = true; break;
                    }
                }
            } else if (h.y > 401) {
                if (h.x < 155) back = true;
                else if (h.x < 329) again = true;
                else accept = true;
            } else if (leaving_) accept = true;
            else if (page_ == Page::Room) {
                if (h.y < 125) y = 1;
                else if (h.x < 185 || h.x > 455) x = h.x < 185 ? -1 : 1;
                else accept = true;
            }
        }
        if (leaving_) {
            if (back || start) {
                leaving_ = false;
                return false;
            }
            if (!accept) continue;
            leaving_ = false;
            back = true;
        }
        // Whoever is ready goes back to the choice, and another player here gives the place up
        const bool staysHere = back && page_ == Page::Room && service()->state().phase == Phase::Lobby && (i || (seatOf(i) && seatOf(i)->ready));
        if (back && !staysHere && page_ == Page::Room && service()->state().phase != Phase::Watching) {
            if (!directory_) return true;
            loadError_.clear();
            directory_->leave();
            boxes_.clear(), talk_.clear();
            page_ = Page::Browser;
            return false;
        }
        if (x || y || accept || back || again || start) input(i, x, y, accept, back, start, again);
    }
    return false;
}

void Rooms::header(Canvas& canvas, const std::string& name) {
    canvas.wall();
    girder_.draw(canvas, c.now(), name);
    drawHint(canvas, c.now(), 56, 414, 1, c.texts["back"], Pad::B);
    if (canvas.touching) drawTouchBack(canvas, c.texts);
}

SignInPage& Rooms::signInPage() {
    if (!signIn_) signIn_ = std::make_unique<SignInPage>(c, *directory_);
    return *signIn_;
}

OwnPage& Rooms::ownPage() {
    if (!own_) own_ = std::make_unique<OwnPage>(c, *directory_, [this] { return profile(); });
    return *own_;
}

bool Rooms::signIn(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    const auto ask = signInPage().step(hands, before);
    switch (ask) {
        case SignInPage::Ask::None: break;
        case SignInPage::Ask::Leave: return true;  // also while a server doesn't answer
        case SignInPage::Ask::SignIn:
        case SignInPage::Ask::Create:
            createAccount_ = ask == SignInPage::Ask::Create;
            write(Page::Name);
            break;
        case SignInPage::Ask::Guest: directory_->guest(); break;
        case SignInPage::Ask::Discord: showDiscord(); break;
    }
    return false;
}

void Rooms::own(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before) {
    switch (ownPage().step(hands, before)) {
        case OwnPage::Ask::None: break;
        case OwnPage::Ask::Changed: linked_->changed(); break;
        case OwnPage::Ask::Leave: page_ = Page::Browser; break;
        case OwnPage::Ask::Discord: showDiscord(); break;
        case OwnPage::Ask::SignOut:
            page_ = Page::Browser;
            directory_->signOut();
            break;
    }
}

std::string lobbyWinner(const online::PageState& state, const Lists& lists, const Texts& texts) {
    const auto& result = state.result;
    if (!result.winner || *result.winner >= result.standings.size()) return {};
    const auto& winner = result.standings[*result.winner];
    std::string name;
    if (winner.player && *winner.player < state.setup.players.size()) name = state.setup.players[*winner.player].name;
    else if (winner.character < lists.characters.size()) name = lists.characters[winner.character].name;
    if (name.empty()) return {};
    return Texts::fill(texts["wins"], {name, ""}) + "   " + std::to_string(winner.score);
}

Box Rooms::Panel::at(double now) const {
    const float t = std::clamp(static_cast<float>((now - since) / 0.35), 0.0f, 1.0f), rest = (1 - t) * (1 - t) * (1 - t);
    const auto blend = [rest](float a, float b) { return b + (a - b) * rest; };
    return {blend(from.x, to.x), blend(from.y, to.y), blend(from.w, to.w), blend(from.h, to.h)};
}

std::pair<std::string, Argb> Rooms::note(const online::PageState& state) const {
    if (state.phase == Phase::Results) return {lobbyWinner(state, c.lists, c.texts), colour::kGreen};
    // They take turns: a place for one more controller here, the last line of the chat, and what the server warns of
    std::vector<std::pair<std::string, Argb>> all;
    for (size_t p = 1; p < kSeats && all.empty(); ++p)
        if (last_[p].there && canSit(p)) all.push_back({Texts::fill(c.texts["online_sit"], {std::to_string(p + 1)}), colour::kWhite});
    if (!state.room.chat.empty()) all.push_back({state.room.chat.back().account + "   " + state.room.chat.back().text, colour::kWhite});
    if (directory_)
        for (auto& line : warnings(c.texts, directory_->news)) all.push_back({std::move(line), kAlarm});
    if (all.empty()) return {};
    return all[static_cast<size_t>(c.steps / 90) % all.size()];
}

void Rooms::arrange(const online::PageState& state) {
    const auto* me = local(state);
    const size_t own = me ? std::min(me->seats.size(), kSeats) : 0;
    std::vector<Place> places;
    for (size_t pad = 0; pad < own; pad++) places.push_back({me->peer, pad});
    std::vector<Place> there;
    for (const auto& member : state.room.members)
        for (size_t pad = member.peer == state.self ? own : 0; pad < member.seats.size(); pad++) there.push_back({member.peer, pad});
    // Whoever goes leaves a place, which the last one takes; the others stay
    for (size_t i = 0; i < others_.size();) {
        if (std::ranges::find(there, others_[i]) != there.end()) i++;
        else others_[i] = others_.back(), others_.pop_back();
    }
    for (const Place& place : there)
        if (std::ranges::find(others_, place) == others_.end()) others_.push_back(place);

    Seating next = seating(own, others_.size(), left_, right_, note(state).first.empty() ? 443 : 419);
    const double now = c.now();
    const bool first = boxes_.empty();
    if (!first && !next.sameGrid(seating_)) gridSince_ = now;
    if (!first && !next.sameGrid(seating_)) {
        // Other places for everybody: each goes to the nearest one that is free, whoever has just come takes what is left
        struct Way {
            float far;
            size_t who, seat;
        };
        std::vector<Way> ways;
        for (size_t i = 0; i < others_.size(); i++) {
            const auto found = boxes_.find(others_[i]);
            const Box was = found == boxes_.end() ? Box{} : found->second.at(now);
            for (size_t seat = 0; seat < others_.size(); seat++) {
                const Box& to = next.seats[own + seat];
                ways.push_back({found == boxes_.end() ? 1e9f + static_cast<float>(seat) * 1e3f : std::hypot(to.x + to.w / 2 - was.x - was.w / 2, to.y + to.h / 2 - was.y - was.h / 2), i, seat});
            }
        }
        std::ranges::stable_sort(ways, {}, &Way::far);
        std::vector<std::optional<Place>> taken(others_.size());
        std::vector<bool> placed(others_.size());
        for (const Way& way : ways)
            if (!placed[way.who] && !taken[way.seat]) placed[way.who] = true, taken[way.seat] = others_[way.who];
        for (size_t i = 0; i < taken.size(); i++) others_[i] = *taken[i];
    }
    places.insert(places.end(), others_.begin(), others_.end());
    std::vector<uint8_t> teams;
    for (const Place& place : places)
        for (const auto& member : state.room.members)
            if (member.peer == place.first) teams.push_back(member.seats[place.second].team);
    // Only when something is new, for this looks at many ways to stand
    if (places != stand_.places || teams != stand_.teams || first || !next.sameGrid(seating_))
        stand_ = {places, teams, std::ranges::count(teams, 0) == static_cast<std::ptrdiff_t>(teams.size()) ? next.seats : grouped(next, own, teams)};
    seating_ = std::move(next);
    std::map<Place, Panel> panels;
    for (size_t i = 0; i < places.size(); i++) {
        const Box& to = stand_.boxes[i];
        const auto found = boxes_.find(places[i]);
        if (found != boxes_.end()) panels[places[i]] = found->second.to == to ? found->second : Panel{found->second.at(now), to, now};
        else if (first) panels[places[i]] = {to, to};
        else panels[places[i]] = {{to.x + to.w * 0.4f, to.y + to.h * 0.4f, to.w * 0.2f, to.h * 0.2f}, to, now};
    }
    boxes_.swap(panels);
}

std::string roomRefusal(const Texts& t, online::lobby::Admission reason) {
    using online::lobby::Admission;
    switch (reason) {
    case Admission::Joined: return {};
    case Admission::NotHost: return t["spy_changed"];
    case Admission::Invalid: return t["online_failed"];
    case Admission::Banned: return t["spy_removed"];
    case Admission::Password: return t["spy_password"];
    case Admission::Version: return t["spy_version"];
    case Admission::Edition: return t["spy_edition"];
    case Admission::Content:
    case Admission::BossBash:
    case Admission::Weapons: return t["spy_content"];
    case Admission::Phone: return Texts::fill(t["online_phone"], {std::to_string(online::lobby::kPhoneLimit)});
    case Admission::Full: return t["online_full"];
    case Admission::Duplicate: return t["spy_in_use"];
    }
    return t["online_failed"];
}

void Rooms::room(Canvas& canvas, const online::PageState& state, double now) {
    const Texts& t = c.texts;
    const auto& room = state.room;
    const RoomSettings& s = room.settings;
    if (state.phase == Phase::Joining || state.phase == Phase::Failed || state.phase == Phase::Loading || leaving_) {
        header(canvas, t["online_rooms"]);
        if (leaving_) return label(canvas, "{accept} " + t["online_leave"], 320, 200, 510, 1.25f);
        const auto message = state.phase == Phase::Failed || !loadError_.empty() ? t["online_failed"] : state.phase == Phase::Joining ? t["online_connecting"] : t[69];
        label(canvas, message, 320, 190, 565, 1.1f);
        if (state.refusal) label(canvas, roomRefusal(t, *state.refusal), 320, 232, 550);
        else if (!directory_) label(canvas, loadError_.empty() ? state.error : loadError_, 320, 232, 550);
        else if (!loadError_.empty()) label(canvas, t["spy_content"], 320, 232, 550);
        return;
    }
    if (canvas.left() != left_ || canvas.right() != right_) {  // the window has changed, or this is the first picture
        left_ = canvas.left(), right_ = canvas.right();
        boxes_.clear();
        arrange(state);
    }
    canvas.background(colour::kPage);  // no seams here, the beams of the frames are enough
    const bool results = state.phase == Phase::Results;
    const bool grid = seating_.rows > 0;
    if (grid) drawGrid(canvas, seating_, static_cast<float>((now - gridSince_) / 0.35));
    const float edge = grid ? seating_.beam() / 2 : 0;
    const auto here = pads();
    const auto seatOf = [&](const Place& place) -> std::pair<const Member*, const online::lobby::Seat*> {
        for (const auto& member : room.members)
            if (member.peer == place.first && place.second < member.seats.size()) return {&member, &member.seats[place.second]};
        return {};
    };
    const auto draw = [&](const Place& place, const Panel& panel) {
        const auto [member, seat] = seatOf(place);
        if (!member) return;
        const size_t pad = place.second;
        const bool own = member->peer == state.self && pad < kSeats;
        SeatCard card;
        card.name = seat->name, card.ready = seat->ready && !results;
        card.host = room.members.size() > 1 && member->peer == state.host && pad == 0;
        card.driver = seat->character && *seat->character < c.lists.characters.size() ? &c.lists.characters[*seat->character] : nullptr;
        card.status = seat->ready ? t["online_ready"] : t["online_choose"];
        const size_t hands = own && pad < here.size() ? here[pad] : pad;
        if (own) card.pad = static_cast<int>(hands);
        card.avatar = seat->avatar;
        if (member->waiting) card.status = t[member->watching ? "online_watch" : "online_waiting"], card.says = true;
        else if (results) {
            card.status.clear(), card.says = true;
            for (const auto& standing : state.result.standings)
                if (standing.player && *standing.player < state.setup.players.size() && state.setup.players[*standing.player].name == seat->name)
                    card.status = std::to_string(standing.score);
        }
        Box box = panel.at(now);
        const bool moves = !(box == panel.to);
        box = {box.x + edge, box.y + edge, box.w - 2 * edge, box.h - 2 * edge};
        if (box.w < 8 || box.h < 6) return;
        if (moves) canvas.area(box.x - 2, box.y - 2, box.x + box.w + 2, box.y + box.h + 2, 0xff393840);  // a frame of its own goes with it
        const Box still{panel.to.x + edge, panel.to.y + edge, panel.to.w - 2 * edge, panel.to.h - 2 * edge};
        if (seat->team) card.sign = view::teamSign(seat->team), card.team = view::teamColour(seat->team);
        const SeatKind kind = kindOf(still, canvas.pixels(), canvas.touching);
        if (!own || !card.driver || state.phase != Phase::Lobby) {
            drawSeat(canvas, c.lists, card, box, kind);
            return drawTeam(canvas, card, box, kind);
        }
        // Who plays here has the same panel as on the sign-in page
        Canvas part = drawGround(canvas, true, box, seat->ready);
        part.buttons = {c.state.shownTo[hands]};
        drawCharacterPanel(part, t, now, {card.driver, seat->ready, seat->name, {}, waitsFor(state)});
        drawPadNumber(part, hands);
        if (card.host) part.picture("mark-host", 226, 50, 254, 78);
        drawTeam(canvas, card, box, SeatKind::Full);
    };
    const bool still = std::ranges::all_of(boxes_, [now](const auto& panel) { return panel.second.at(now) == panel.second.to; });
    if (!grid && !still) drawCharacterFrame(canvas);
    // Who moves goes over the others, and who plays here over everybody
    for (const bool own : {false, true})
        for (const bool moving : {false, true})
            for (const auto& [place, panel] : boxes_)
                if ((place.first == state.self) == own && !(panel.at(now) == panel.to) == moving) draw(place, panel);
    if (!grid && still) drawCharacterFrame(canvas);
    if (const auto [line, tone] = note(state); !line.empty()) {  // over the beam in the middle, or between the grid and the lower strip
        const float at = grid ? 420 : 227;
        grid ? canvas.area(canvas.left(), at, canvas.right(), 443, colour::kDarkGreen) : canvas.area(48, at, 592, at + 26, colour::kDarkGreen);
        label(canvas, line, 320, at + (grid ? 0.5f : 1), 537, results ? 0.8f : 0.7f, tone);
    }
    if (state.phase == Phase::Lobby && room.countdown)  // it falls in and out behind the two strips
        drawCountdown(canvas, static_cast<float>((room.countdown - (now - c.now()) * 1000) / 1000));
    strip(canvas, 3, 32);
    // What is played, with the same space between all
    const std::array what{(state.original() ? "* " : "") + place(s, &room), view::eventName(t, eventOf(s)) + " " + goal(t, s), difficultyName(t, s.difficulty),
                          t[s.rules.overdrive() ? "overdrive_rules" : "xbox_rules"], std::to_string(room.players()) + "/" + std::to_string(s.capacity)};
    constexpr float kWhat = 0.8f, kRoom = 552, kMost = 30, kLeast = 15, kBetween = static_cast<float>(what.size() - 1);
    std::array<float, what.size()> wide{};
    std::ranges::transform(what, wide.begin(), [&](const std::string& one) { return canvas.textSize(one, kWhat, true)[0]; });
    const float all = std::accumulate(wide.begin(), wide.end(), 0.0f), narrow = std::min(1.0f, (kRoom - kLeast * kBetween) / all);
    const float gap = std::min(kMost, (kRoom - all * narrow) / kBetween);
    float x = 320 - (all * narrow + gap * kBetween) / 2;
    for (size_t i = 0; i < what.size(); i++) {
        label(canvas, what[i], x + wide[i] * narrow / 2, 5, wide[i] * narrow + 1, kWhat);
        x += wide[i] * narrow + gap;
    }
    strip(canvas, 446, 477);
    if (state.phase == Phase::Lobby) {  // the panels have the buttons for the choice
        label(canvas, "{again} " + t["online_chat"], 220, 447, 150);
        canvas.turned("miscarrow-on", 342, 461, 10, 10, {.turn = 1.5707963f});
        label(canvas, t[112], 420, 447, 130);
        return;
    }
    label(canvas, "{back} " + t["online_leave"], 95, 447, 104);
    if (results) return label(canvas, "{accept} " + t["back"], 420, 447, 255);
    label(canvas, "{again} " + t["online_chat"], 196, 447, 87);
    canvas.turned("miscarrow-on", 255, 461, 10, 10, {.turn = 1.5707963f});
    label(canvas, t[112], 313, 447, 96);
    label(canvas, "{accept} " + t["online_watch"], 417, 447, 104);
}

float Rooms::keysTop() const { return page_ == Page::Chat ? kKeysBesideChat : createAccount_ && page_ == Page::Name ? kKeysOverRule : kKeysTop; }
float Rooms::keysLeft() const { return page_ == Page::Chat ? 320 + chatWide_ / 2 - 15 - kKeysWide : kKeysLeft; }

// The shoulders of any pad, and again while they are held; a finger pulls the lines with it
void Rooms::scrollChat(const std::array<Hands, kSeats>& hands) {
    constexpr int kFirst = 11, kEach = 6;  // steps
    const int way = std::ranges::any_of(hands, &Hands::older) - std::ranges::any_of(hands, &Hands::newer);
    if (!way) scrolled_ = 0;
    else if (++scrolled_ == 1 || (scrolled_ >= kFirst && (scrolled_ - kFirst) % kEach == 0)) talk_.page(way);
    for (const Hands& h : hands)
        if (h.swipe) talk_.scroll(static_cast<int>(std::round(h.swipe / Talk::kEach)));
}

void Rooms::type(Canvas& canvas) {
    const bool account = page_ == Page::Name || page_ == Page::Password;
    const auto& title = c.texts[page_ == Page::Chat ? "online_chat" : page_ == Page::Name ? "spy_name" : "online_password"];
    header(canvas, account ? c.texts[createAccount_ ? "spy_create" : "spy_in"] : title);
    const float top = keysTop(), end = top + keyboard_.height();
    const bool rule = top == kKeysOverRule;
    if (page_ == Page::Chat) {
        chatWide_ = std::clamp(canvas.right() - canvas.left() - 40, kChatLeast, kChatMost);
        const Member* me = local(service()->state());
        talk_.draw(canvas, 320 - chatWide_ / 2, keysLeft() - 23, me ? me->account : std::string(), c.now());
    }
    const float left = keysLeft(), right = left + kKeysWide;
    canvas.area(left - 15, top - 16, right + 14, end + (page_ == Page::Chat ? Talk::kBottom - end : rule ? 64 : 16), colour::kPanel);
    canvas.area(left - 8, top - 5, right + 7, end + 8, 0xffc0c0c0);
    keyboard_.draw(canvas, left, top, title);
    // The server's rule for a new name, before it says no
    if (rule) canvas.text(canvas.wrapped(c.texts["spy_rule"], 270, 0.7f, true), keyboard_.refused() ? colour::kTrademark : colour::kWhite, 320, end + 9, {.scale = 0.7f, .centred = true, .shadow = true, .small = true, .maxWidth = 274});
    keyboard_.drawFoot(canvas, c.texts[page_ == Page::Chat ? "online_send" : page_ == Page::Name ? "continue" : createAccount_ && account ? "spy_create" : account ? "spy_in" : "online_send"]);
}

void Rooms::drawSkip(Canvas& canvas) const {
    const auto vote = service() ? service()->skipVote() : std::nullopt;
    if (!vote) return;
    const std::string line = "{accept} " + c.texts["online_skip"] + " " + std::to_string(vote->votes) + "/" + std::to_string(vote->needed);
    canvas.text(line, colour::kWhite, 320, 436, {.scale = 0.6f, .centred = true, .shadow = true});
}

void Rooms::draw(Canvas& canvas, float ahead) {
    drawPage(canvas, ahead);
    // The lobby has two strips of its own and says it between them
    if (!directory_ || page_ == Page::Room) return;
    sign_.draw(canvas, c.texts, directory_->news, c.now() + static_cast<double>(ahead) / kStepsPerSecond);
    if (canvas.touching) drawTouchBack(canvas, c.texts);
}

void Rooms::drawPage(Canvas& canvas, float ahead) {
    const double now = c.now() + static_cast<double>(ahead) / kStepsPerSecond;
    switch (page_) {
        case Page::Account:
        case Page::Own:
            page_ == Page::Own ? ownPage().draw(canvas, now) : signInPage().draw(canvas, now);
            return;
        case Page::Discord:
            discord_->draw(canvas, now);
            return;
        case Page::Name:
        case Page::Password: return type(canvas);
        case Page::Browser:
            if (!games_) games_ = std::make_unique<GamesPage>(c, *directory_);
            return games_->draw(canvas, now);
        case Page::Room: return room(canvas, service()->state(), now);
        case Page::Setup: return setup_->draw(canvas, now);
        case Page::Chat:
        case Page::Key: return type(canvas);
        case Page::Outdated: return drawOutdated(canvas);
    }
}

void Rooms::drawOutdated(Canvas& canvas) {
    header(canvas, c.texts["update_title"]);
    canvas.area(96, 126, 544, 366, colour::kPanel);
    canvas.area(110, 140, 544, 366, colour::kDarkGreen);
    canvas.text(canvas.wrapped(refusal(c.texts, *directory_), 400, 0.9f), colour::kWhite, 327, 156, {.scale = 0.9f, .centred = true, .maxWidth = 410});
    canvas.text(canvas.wrapped(c.texts["update_how"], 400, 0.9f), colour::kGreen, 327, 262, {.scale = 0.9f, .centred = true, .maxWidth = 410});
}

}  // namespace rerun::shell
