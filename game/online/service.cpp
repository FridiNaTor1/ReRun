#include "online/service.h"

#include <algorithm>
#include <set>

#include "data/disc.h"
#include "online/lobby/lots.h"
#include "online/session/session.h"
#include "online/session/wire.h"

namespace rerun::online {
namespace {
constexpr uint8_t kFinished = 0xa6;
constexpr uint8_t kStandings = 0xa7;
constexpr uint64_t kCursorMs = 200, kCursorLostMs = 1500;

lobby::Settings matchSettings(lobby::Settings settings) {
    if (settings.content == "xbox")
        for (const auto& weapon : kLaterWeapons) settings.rules.weaponsOff.set(weapon.number, true);
    return settings;
}

const lobby::Member* member(const lobby::State& room, Peer id) {
    const auto it = std::ranges::find(room.members, id, &lobby::Member::peer);
    return it == room.members.end() ? nullptr : &*it;
}
}  // namespace

struct Service::Impl {
    Link& link;
    lobby::Member local;
    lobby::Settings installed;
    lobby::Lobby lobby;
    PageState page;
    std::vector<std::string> order;
    std::map<Peer, std::string> connected;
    bool requested = false, finished = false, returning = false, reported = false;
    std::set<Peer> done, invited;
    bool predicts = true;
    uint64_t resultsMs = 0;
    lobby::State launch;
    std::optional<session::Offer> offer;
    std::shared_ptr<const LevelData> data;
    std::unique_ptr<session::Session> match;
    std::vector<Message> loading;
    // Where the players here have their cursors, until the host's room says so
    struct Cursor { match::CharacterId character; uint8_t look; std::optional<uint64_t> sent; };
    std::map<uint8_t, Cursor> cursors;
    uint64_t clock = 0;
    std::optional<uint64_t> cursorSent, cursorsOut;

    Impl(Link& transport, Peer host, lobby::Member me, lobby::Settings settings)
        : link(transport), local(std::move(me)), installed(std::move(settings)),
          lobby(host == link.self() ? lobby::Lobby(link, local, installed) : lobby::Lobby(link, host)) {
        page.self = link.self();
        page.content = local.content.empty() ? installed.content : local.content;
        sync();
    }

    void fail(std::string reason) {
        page.phase = Phase::Failed;
        page.error = std::move(reason);
    }

    void reset() {
        match.reset();
        data.reset();
        loading.clear();
        offer.reset();
        launch = {};
        page.local.clear();
        page.setup = {};
        page.result = {};
        page.table = {};
        page.champion.reset();
        page.entrants.clear();
        page.goesOn = false, page.nextMs = 0;
        page.following = page.catchingUp = page.migrating = false;
        finished = returning = reported = false;
        resultsMs = 0;
        done.clear();
        invited.clear();
    }

    void load(const lobby::State& frozen) {
        launch = frozen;
        launch.revision = frozen.matchRevision;
        auto& setup = page.setup;
        setup.level = launch.settings.arena;
        launch.settings = matchSettings(frozen.settings);
        setup.rules = launch.settings.rules;
        setup.mode = launch.settings.mode, setup.variant = launch.settings.variant;
        setup.seed = launch.seed;
        setup.opening = launch.opening;
        for (const auto& m : launch.members) if (!m.waiting) {
            for (const auto& seat : m.seats) {
                if (!seat.character || !seat.ready) return fail("Missing selection at match start");
                if (m.peer == page.self) page.local.push_back(setup.players.size());
                setup.players.push_back({.name = seat.name, .character = *seat.character, .difficulty = launch.settings.difficulty, .team = seat.team});
            }
        }
        if (setup.teams()) setup.teamCount = match::teamsFor(lobby::carsOf(launch));
        page.table = launch.table;
        launch.table.prepare(setup);
        page.phase = Phase::Loading;
    }

    void overlay() {
        const auto mine = std::ranges::find(page.room.members, page.self, &lobby::Member::peer);
        std::erase_if(cursors, [&](auto& entry) {
            auto& [slot, cursor] = entry;
            if (page.room.running || mine == page.room.members.end() || slot >= mine->seats.size() || mine->seats[slot].ready) return true;
            auto& seat = mine->seats[slot];
            if (cursor.sent && ((seat.character == cursor.character && seat.look == cursor.look) || clock - *cursor.sent > kCursorLostMs)) return true;
            if (taken(seat, cursor.character)) return true;
            seat.character = cursor.character, seat.look = cursor.look;
            return false;
        });
    }

    bool taken(const lobby::Seat& seat, match::CharacterId character) const {
        if (!page.room.oneOfEach()) return false;
        for (const auto& m : page.room.members) for (const auto& other : m.seats)
            if (&other != &seat && other.character == character) return true;
        return false;
    }

    bool hover(uint8_t slot, match::CharacterId character, uint8_t look) {
        const auto* me = member(page.room, page.self);
        if (!me || slot >= me->seats.size() || character >= page.room.settings.characters || look > 2 ||
            taken(me->seats[slot], character)) return false;
        cursors[slot] = {character, look, {}};
        sendCursors();
        sync();
        return true;
    }

    void sendCursors() {
        if (cursorSent && clock - *cursorSent < kCursorMs) return;
        for (auto& [slot, cursor] : cursors) if (!cursor.sent && lobby.choose(slot, cursor.character, cursor.look, false))
            cursor.sent = cursorSent = clock;
    }

    void sync() {
        page.host = lobby.host();
        page.refusal = lobby.refusal();
        if (page.refusal) return fail(std::string(lobby::reason(*page.refusal)));
        const auto& room = lobby.state();
        if (room.members.empty() || page.phase == Phase::Failed) return;
        if (page.room != room) {
            for (const auto& m : page.room.members) if (!member(room, m.peer)) {
                if (page.left.size() >= match::kMaxPlayers) page.left.erase(page.left.begin());
                page.left.push_back(m);
            }
            page.room = room;
        }
        overlay();
        const auto* me = member(room, page.self);
        if (!me) return fail("Removed from the room");
        if (!room.running) {
            if (page.phase == Phase::Results && !returning) {
                if (page.goesOn) end();
                return;
            }
            if (launch.running) reset();
            page.phase = Phase::Lobby;
            return;
        }
        // The next level of a series, or the same one begun anew by another host
        if (launch.running && launch.matchRevision != room.matchRevision) {
            reset();
            page.phase = Phase::Lobby;
        }
        if (page.phase != Phase::Lobby && page.phase != Phase::Joining && (page.phase != Phase::Waiting || me->waiting)) return;
        if (me->waiting) page.phase = Phase::Waiting;
        else load(room);
    }

    // The level is over for this machine
    void finish(match::MatchResult result) {
        page.result = std::move(result);
        page.phase = Phase::Results;
        if (!launch.settings.series || page.table.levels() != launch.round) return;
        page.entrants = page.table.entrantsOf(page.setup, page.result);
        page.table.count(page.setup, page.result);
        page.goesOn = follows();
        page.nextMs = page.goesOn ? kBetweenLevels : 0;
        if (!page.goesOn) findChampion();
    }
    void findChampion() {
        const auto places = page.table.ranking();
        if (places.empty()) return;
        const auto best = page.table.teams.empty() ? places.front() : page.table.members(static_cast<uint8_t>(places.front().index + 1)).front();
        const auto at = std::ranges::find(page.entrants, best.index);
        if (at == page.entrants.end()) return;
        page.champion = static_cast<size_t>(at - page.entrants.begin());
        if (match) match->showOf(*page.champion);
    }
    bool follows() const { return !page.table.finished() && page.table.ranking().size() > 1; }
    // This was the last level
    void end() {
        page.goesOn = false, page.nextMs = 0;
        findChampion();
    }
    std::set<std::string> names() const {
        std::set<std::string> out;
        for (const auto& m : page.room.members) for (const auto& seat : m.seats) out.insert(seat.name);
        return out;
    }
    // Who goes on: the players who are still in the room. One who only stood still until the computer took the car, or who has lost the
    // connection and is back, has it again
    void present() {
        const auto here = names();
        for (size_t i = 0; i < page.entrants.size(); i++) {
            const auto& began = page.result.standings.at(i).began;
            if (!began || *began >= page.setup.players.size() || page.entrants[i] >= page.table.entrants.size()) continue;
            const auto& name = page.setup.players[*began].name;
            if (here.contains(name)) page.table.entrants[page.entrants[i]].name = name, page.table.entrants[page.entrants[i]].out = false;
        }
        page.table.present(here, page.setup.rules.computerCars);
    }

    // A guest who fell too far behind to play can still be in staging.
    // Give it the host's scoreboard before closing this round. This never
    // adds steps, deeds or unlocks to the guest's confirmed timeline.
    std::vector<uint8_t> standings() const {
        using session::wire::put;
        std::vector<uint8_t> packet{kStandings};
        put(packet, launch.revision, 8);
        put(packet, page.result.wonAtStep, 4);
        put(packet, page.result.winner.value_or(255), 1);
        for (const auto& row : page.result.standings) {
            put(packet, row.player.value_or(255), 1);
            put(packet, row.character, 2);
            put(packet, row.score, 4);
            put(packet, row.gates, 4);
            put(packet, row.deaths, 4);
            put(packet, row.place, 1);
            put(packet, row.gone, 1);
        }
        return packet;
    }

    void scoreboard(const Message& msg) {
        if (!msg.reliable || msg.from != page.host || page.hosting() || !match ||
            (page.phase != Phase::Playing && page.phase != Phase::Watching)) return;
        const size_t count = match->timeline().result().standings.size();
        if (!count || count > match::kMaxPlayers || msg.bytes.size() != 14 + 17 * count) return;
        ByteReader in(msg.bytes, 1);
        if (session::wire::number(in) != launch.revision) return;
        match::MatchResult result;
        result.wonAtStep = in.u32();
        const auto winner = in.u8();
        if (winner >= count && winner != 255) return;
        if (winner != 255) result.winner = winner;
        result.standings.resize(count);
        for (size_t i = 0; i < count; ++i) {
            auto& row = result.standings[i];
            // Who drove at the start is the same everywhere
            const auto& own = match->timeline().result().standings[i];
            row.began = own.began, row.computer = own.computer, row.team = own.team;
            const auto player = in.u8();
            if (player != 255 && player >= page.setup.players.size()) return;
            if (player != 255) row.player = player;
            row.character = in.u16();
            if (row.character >= data->characters.size()) return;
            row.score = static_cast<int32_t>(in.u32());
            row.gates = static_cast<int32_t>(in.u32());
            row.deaths = static_cast<int32_t>(in.u32());
            for (const int points : {row.score, row.gates, row.deaths})
                if (points < -session::wire::kMostPoints || points > session::wire::kMostPoints) return;
            row.place = in.u8();
            if (row.place >= static_cast<int>(count)) return;
            row.gone = in.u8();
        }
        result.over = true;
        reported = true;
        finish(std::move(result));
    }

    void receive(const Message& msg) {
        if (msg.bytes.empty()) return;
        if (lobby::Lobby::joinRequest(msg)) {
            lobby.admit(msg, connected, order);
            sync();
        } else if (msg.bytes.front() == kStandings) {
            scoreboard(msg);
        } else if (msg.bytes.front() == kFinished) {
            // Also from one who is through before this machine is, or before it knows that it is the host now: it says so only once
            if (msg.reliable && msg.bytes.size() == 9 && match) {
                ByteReader in(msg.bytes);
                in.u8();
                if (session::wire::number(in) == launch.revision && member(page.room, msg.from)) done.insert(msg.from);
            }
        } else if (msg.bytes.front() < session::wire::Ready) {
            if (lobby.accept(msg)) sync();
        } else if (msg.bytes.front() == session::wire::Setup) {
            if (page.phase != Phase::Waiting || msg.from != page.host) return;
            try {
                auto incoming = session::readOffer(msg, page.host, matchSettings(page.room.settings));
                if (incoming.room.revision != page.room.matchRevision || member(incoming.room, page.self)) return;
                launch = incoming.room;
                launch.matchRevision = launch.revision;
                launch.round = page.room.round;
                page.table = launch.table = page.room.table;
                page.setup = incoming.setup;
                offer = std::move(incoming);
                page.phase = Phase::Loading;
            } catch (const FormatError& error) {
                fail(error.what());
            }
        } else if (match) match->accept(msg);
        else if (page.phase == Phase::Loading && page.hosting() && msg.bytes.front() == session::wire::Ready &&
                 msg.reliable && member(launch, msg.from) && loading.size() < match::kMaxPlayers)
            loading.push_back(msg);
    }

    void results(uint32_t elapsed) {
        resultsMs += elapsed;
        page.nextMs = page.goesOn && resultsMs < kBetweenLevels ? static_cast<uint32_t>(kBetweenLevels - resultsMs) : 0;
        if (!page.hosting()) {
            if (page.goesOn && !page.nextMs) {  // the host does the same
                present();
                if (!follows()) end();
            }
            if (!finished) {
                std::vector<uint8_t> packet{kFinished};
                session::wire::put(packet, launch.revision, 8);
                finished = link.send(page.host, packet, true);
            }
            return;
        }
        // Keep sending the last missing lines until each connected guest
        // has the result. A stalled receiver must not hold the next room.
        if (!returning && !page.goesOn) return;
        bool retry = false;
        for (const auto& m : page.room.members) {
            if (m.peer == page.self || (m.waiting && !m.watching) || done.contains(m.peer)) continue;
            if (resultsMs < 5000) return;
            if (link.state(m.peer) != State::Connected) continue;
            if (link.send(m.peer, standings(), true)) done.insert(m.peer);
            else retry = true;
        }
        // Allow a full send window to drain, up to the connection timeout.
        if (retry && resultsMs < (page.goesOn ? kBetweenLevels : 0) + 10000) return;
        if (page.goesOn) return goOn();
        lobby.running(false);
        sync();
    }

    // The match cannot go on under this host. A series begins the level again with whoever is left, else the room is a lobby again
    void beginAnew() {
        auto table = launch.table;
        table.present(names(), page.setup.rules.computerCars);
        const bool others = table.levels() ? table.ranking().size() > 1 : lobby::carsOf(page.room) > 1;
        if (!launch.settings.series || !others || !lobby.next(std::move(table), launch.seed + 1)) lobby.running(false);
        sync();
    }

    void goOn() {
        if (page.nextMs) return;
        present();
        // Not if the others have left meanwhile: then this was the last level
        if (!follows() || !lobby.next(page.table, launch.seed * 0x9e3779b1u + 1)) end();
        if (!page.goesOn && page.room.members.front().waiting) lobby.running(false);  // nobody who has driven can go on
        sync();
    }
};

Service::Service(Link& link, lobby::Member host, lobby::Settings settings)
    : impl(std::make_unique<Impl>(link, link.self(), std::move(host), std::move(settings))) {}

Service::Service(Link& link, Peer host, lobby::Member local, lobby::Settings installed)
    : impl(std::make_unique<Impl>(link, host, std::move(local), std::move(installed))) {}

Service::~Service() = default;
const PageState& Service::state() const { return impl->page; }
const session::Timeline* Service::timeline() const { return impl->match ? &impl->match->timeline() : nullptr; }
std::vector<match::Correction> Service::takeCorrections() { return impl->match ? impl->match->takeCorrections() : std::vector<match::Correction>{}; }

std::optional<Service::Health> Service::health() const {
    if (!impl->match) return {};
    const auto& m = *impl->match;
    return Health{m.predicted(), m.correctedThrough(), m.repairing(), m.catchingUp()};
}

bool Service::choose(uint8_t slot, match::CharacterId character, uint8_t look, bool ready) {
    if (state().phase != Phase::Lobby) return false;
    const auto* me = member(state().room, state().self);
    if (!state().hosting() && !ready && me && slot < me->seats.size() && !me->seats[slot].ready) return impl->hover(slot, character, look);
    if (!impl->lobby.choose(slot, character, look, ready)) return false;
    impl->cursors.erase(slot);
    impl->sync();
    return true;
}

bool Service::say(std::string_view text) {
    if (!impl->lobby.say(text)) return false;
    impl->sync();
    return true;
}

bool Service::seats(const std::vector<std::string>& names, std::span<const uint8_t> avatars) {
    if (state().phase != Phase::Lobby || !impl->lobby.seats(names, avatars)) return false;
    impl->cursors.clear();
    impl->sync();
    return true;
}

bool Service::configure(lobby::Settings settings) {
    if (!impl->lobby.configure(std::move(settings))) return false;
    impl->sync();
    return true;
}

void Service::company(const std::vector<std::string>& held, const std::map<std::string, uint8_t>& groups) {
    impl->lobby.hold(held);
    impl->lobby.group(groups);
    impl->sync();
}

bool Service::start(uint32_t seed, bool opening) {
    if (state().phase != Phase::Lobby) return false;
    impl->lobby.settle();
    if (!impl->lobby.running(true, seed, opening)) return false;
    impl->page.due = false;
    impl->page.left.clear();
    impl->sync();
    return true;
}

std::optional<session::SkipVote> Service::skipVote() const {
    return impl->match && state().phase != Phase::Results ? impl->match->skipVote() : std::nullopt;
}

bool Service::watch() {
    return state().phase == Phase::Waiting && impl->lobby.watch(true);
}

std::shared_ptr<const LevelData> Service::load(const Disc& disc) {
    if (state().phase != Phase::Loading || timeline()) return {};
    const auto selected = state().original() ? ArenaContent::Xbox : ArenaContent::Later;
    auto level = std::make_shared<LevelData>(disc.level(state().setup.level, selected));
    if (state().setup.coins()) disc.addCoins(*level);
    if (!loaded(level)) return {};
    return level;
}

bool Service::loaded(std::shared_ptr<const LevelData> level) {
    auto& s = *impl;
    if (!level || state().phase != Phase::Loading || s.match) return false;
    if ((level->arenaContent() == ArenaContent::Xbox) != state().original()) {
        s.fail("Loaded arena content differs from the host's selection");
        return false;
    }
    if (const char* reason = match::problem(s.page.setup, level->characters.size())) {
        s.fail(reason);
        return false;
    }
    s.data = std::move(level);
    if (s.offer) s.match = std::make_unique<session::Session>(s.link, *s.offer, *s.data);
    else s.match = std::make_unique<session::Session>(s.link, s.launch, *s.data, s.page.setup);
    s.match->predict(s.predicts);
    for (const auto& message : s.loading) s.match->accept(message);
    s.loading.clear();
    if (state().hosting()) for (const auto& m : s.launch.members)
        if (!member(state().room, m.peer)) s.match->leave(m.peer);
    return true;
}

bool Service::back() {
    auto& s = *impl;
    if (state().phase == Phase::Watching) {
        if (!s.lobby.watch(false)) return false;
        s.reset();
        s.page.phase = Phase::Waiting;
        return true;
    }
    if (state().phase != Phase::Results || (state().goesOn && state().nextMs)) return false;
    s.returning = true;
    if (state().room.running) s.results(0);
    else s.sync();
    return true;
}

void Service::predict(bool on) {
    impl->predicts = on;
    if (impl->match) impl->match->predict(on);
}

void Service::showTable() {
    if (impl->match) impl->match->showTable();
}

void Service::staging(const std::map<Peer, std::string>& connected, std::span<const std::string> order) {
    const auto host = impl->connected.find(state().host);
    // Nobody is left who could answer this one's knock
    if (state().phase == Phase::Joining && host != impl->connected.end() && !connected.contains(host->first) && std::ranges::find(order, host->second) == order.end())
        impl->fail("The host has left the room");
    impl->connected = connected;
    impl->order.assign(order.begin(), order.end());
}

void Service::departed(Peer id) {
    auto& s = *impl;
    const bool replacing = id == state().host;
    if (state().hosting() && s.match) s.match->leave(id);
    s.invited.erase(id);
    s.connected.erase(id);
    s.lobby.departed(id);
    s.sync();
    if (!replacing || !state().room.running || state().host == id) return;
    s.invited.clear();
    if (state().phase == Phase::Results) {
        s.finished = false;
        return;
    }
    if (state().hosting() && state().local.empty()) {
        // The last driver left. A waiting member may host the next
        // match, but cannot inherit a seat from the current one.
        s.lobby.running(false);
        s.sync();
        return;
    }
    if (state().phase == Phase::Waiting) return;
    // Spectators have no seats to transfer. The successor offers its
    // current history again when it has recovered the certain stream.
    if (s.offer && state().local.empty()) {
        s.reset();
        s.page.phase = Phase::Waiting;
        return;
    }
    if (s.match && s.match->changeHost(state().host)) {
        s.page.migrating = true;
        return;
    }
    // No agreed first step yet, or no remaining driver
    if (state().hosting()) s.beginAnew();
}

double Service::tempo() const { return impl->match && impl->page.phase != Phase::Failed ? impl->match->tempo() : 1; }

void Service::advance(uint32_t elapsed, std::span<const match::PlayerInput> hands, bool tempered) {
    auto& s = *impl;
    auto& page = s.page;
    if (page.phase == Phase::Joining && !s.requested) {
        std::vector<std::string> names;
        for (const auto& seat : s.local.seats) names.push_back(seat.name);
        const auto& cfg = s.installed;
        s.requested = s.lobby.requestJoin(cfg.version, cfg.content, cfg.hash, names, s.local.phone, s.local.edition);
    }
    s.clock += elapsed;
    while (auto message = s.link.receive()) s.receive(*message);
    page.due = page.phase == Phase::Lobby && s.lobby.advance(elapsed);
    if (page.phase == Phase::Lobby) {
        s.sendCursors();
        s.sync();
    }
    // Moving cursors alone wait for each other
    if (!s.lobby.hovered()) s.lobby.flush();
    else if (!s.cursorsOut || s.clock - *s.cursorsOut >= kCursorMs) {
        s.cursorsOut = s.clock;
        s.lobby.flush();
    }
    if (!s.match || page.phase == Phase::Failed) return;
    if (s.reported) return s.results(elapsed);  // this machine is behind and may still be the next host
    if (page.hosting() && !s.match->migrating()) for (const auto& m : page.room.members) if (m.waiting) {
        if (m.watching && !s.invited.contains(m.peer) && s.match->invite(m.peer, page.room.follows(m.peer))) s.invited.insert(m.peer);
        if (!m.watching && s.invited.erase(m.peer)) s.match->leave(m.peer);
    }
    std::vector<match::PlayerInput> empty;
    if (hands.empty()) {
        empty.resize(page.local.size());
        hands = empty;
    }
    s.match->advance(elapsed, hands, tempered);
    if (s.match->incompatible()) return s.fail("Match setup differs");
    if (s.match->lost()) return s.beginAnew();
    page.migrating = s.match->migrating();
    page.catchingUp = s.match->catchingUp();
    page.following = s.match->following();
    if (!s.match->running()) return;
    if (page.phase == Phase::Results) return s.results(elapsed);
    page.result = s.match->timeline().result();
    if (page.result.over) {
        s.finish(page.result);
        s.results(elapsed);
    } else page.phase = s.match->watching() ? Phase::Watching : Phase::Playing;
}

}  // namespace rerun::online
