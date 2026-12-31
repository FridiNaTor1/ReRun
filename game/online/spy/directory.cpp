#include "online/spy/directory.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include "data/avatars.h"
#include "data/menu_lists.h"
#include "io/text.h"
#include "online/session/timeline.h"
#include "online/spy/client.h"
#include "online/spy/party.h"
#include "online/spy/config.h"
#include "online/spy/desk.h"
#include "online/spy/journal.h"
#include "online/spy/achievements.h"
#include "online/spy/news.h"
#include "platform/device_login.h"
#include "platform/log.h"
#include "platform/tcp.h"
#include "shell/rooms.h"
#include "shell/run.h"
#include "online/content.h"

namespace rerun::online::spy {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Names = std::map<Peer, std::string>;

std::string issue(uint8_t status) {
    switch (status) {
    case 0: return {};
    case 1: case 2: return "spy_denied";
    case 3: return "spy_taken";
    case 4: return "spy_later";
    case 5: return "spy_capacity";
    case 6: return "spy_disabled";
    case 9: return "spy_suspended";
    case 10: return "spy_version";
    default: return "spy_failed";
    }
}

const char* issue(Refused::Reason reason) {
    switch (reason) {
    case Refused::InUse: return "spy_in_use";
    case Refused::Version: return "spy_version";
    case Refused::Full: return "online_full";
    case Refused::Password: return "spy_password";
    case Refused::Changed: return "spy_changed";
    case Refused::Removed: return "spy_removed";
    case Refused::Timeout: return "spy_timeout";
    }
    return "online_failed";
}

// The service only touches this end. The network worker moves complete messages
// between bounded queues. Never hold the queue lock over a socket call.
struct Bridge final : Link {
    using Route = Journal::Way;
    struct Snapshot {
        Names names;
        std::vector<std::string> order;
        std::map<Peer, Route> routes;
    };
    Peer me;
    std::mutex lock;
    std::deque<Message> in, out;
    size_t sending = 0;
    Snapshot next, current;
    std::deque<Message> inbox;
    explicit Bridge(Peer id) : me(id) {}
    Peer self() const override { return me; }
    State state(Peer id) const override {
        auto i = current.routes.find(id);
        return i == current.routes.end() ? State::Disconnected : i->second.state;
    }
    uint32_t rttMs(Peer id) const override {
        auto i = current.routes.find(id);
        return i == current.routes.end() ? 0 : i->second.ms;
    }
    bool send(Peer to, std::span<const uint8_t> bytes, bool reliable) override {
        if (bytes.size() > (reliable ? kReliable : kDatagram) || state(to) != State::Connected) return false;
        Message packet{to, {bytes.begin(), bytes.end()}, reliable};
        std::lock_guard guard(lock);
        if (out.size() + sending >= 512) return false;
        out.push_back(std::move(packet));
        return true;
    }
    std::optional<Message> receive() override {
        if (inbox.empty()) return {};
        auto packet = std::move(inbox.front());
        inbox.pop_front();
        return packet;
    }
    void pull() {
        std::lock_guard guard(lock);
        current = next;
        if (inbox.empty()) inbox.swap(in);
    }
    void pump(Client& client, Udp& socket) {
        Link& udp = socket.link();
        Snapshot snapshot{client.connected(), client.chat().members()};
        for (auto& [peer, _] : snapshot.names) {
            const auto pings = socket.pings(peer);
            snapshot.routes[peer] = {udp.state(peer), socket.direct(peer), udp.rttMs(peer), pings.asked, pings.lost};
        }
        std::deque<Message> queue;
        size_t space;
        {
            std::lock_guard guard(lock);
            queue.swap(out);
            sending = queue.size();
            space = 512 - in.size();
        }
        std::deque<Message> retry, received;
        for (auto& packet : queue) {
            const auto to = packet.from;
            if (udp.state(to) == State::Connected && !udp.send(to, packet.bytes, packet.reliable) && packet.reliable)
                retry.push_back(std::move(packet));
        }
        while (received.size() < space) {
            auto packet = udp.receive();
            if (!packet) break;
            received.push_back(std::move(*packet));
        }
        std::lock_guard guard(lock);
        sending = 0;
        next = std::move(snapshot);
        while (!retry.empty()) {
            out.push_front(std::move(retry.back()));
            retry.pop_back();
        }
        while (!received.empty()) {
            in.push_back(std::move(received.front()));
            received.pop_front();
        }
    }
};

Peer randomPeer() {
    Peer id = 0;
    for (unsigned char c : nonce(4)) id = (id << 8) | c;
    return id;
}
}  // namespace

// Before the desk starts with it
static Config ready(Config config) {
    platform::Tcp::giveUp = false;
    config.server.version = RERUN_SPY_VERSION;
    return config;
}
// What the lobby's side tells the party's, and the other way round
struct Seen {
    bool inside = false, playing = false;  // seated by the host; in a match
    unsigned players = 0, capacity = 0;
    std::map<std::string, uint8_t> groups;
    bool operator==(const Seen&) const = default;
};
struct Kept {
    std::vector<std::string> held;
    std::map<std::string, uint8_t> groups;
    bool operator==(const Kept&) const = default;
};

struct DirectoryOwner::Impl {
    Config config;
    const Disc& disc;
    shell::Directory page;
    bool hidden;
    // Menu thread.
    std::shared_ptr<Bridge> bridge;
    std::unique_ptr<Service> service;
    uint64_t reported = 0;
    std::optional<Phase> lastPhase;
    Peer lastHost = 0;
    size_t lastPlayers = 0;
    std::string lastRoom;
    Clock::time_point nextScores;  // hidden: what a long match does
    Clock::time_point looked{}, nextLook{}, nextWho{};
    uint32_t player = 0;  // the desk's number of the sign-in that the pages show
    std::optional<Clock::time_point> moved;
    size_t reportedHeld = 0;
    bool signedIn = false;
    Phase lastSeen = Phase::Joining;
    std::optional<Kept> keeping;  // the host's; nothing: we are not, or do not know yet
    std::atomic<uint8_t> picture = avatars::kUsual;  // of the account
    std::atomic<bool> away = false;
    // Worker thread.
    lobby::Settings own;  // what this machine tells the host of another room, whatever its own next room will use
    Account login;
    bool kept = false;
    std::unique_ptr<Udp> udp;
    std::unique_ptr<Client> client;
    std::shared_ptr<Bridge> transport;
    std::optional<lobby::Settings> entering;
    std::string joining;
    Clock::time_point joinDeadline;
    bool announced = false;
    size_t direct = 0, routes = 0;
    std::optional<Party> party;
    Company told;
    std::optional<Kept> toldKept;
    std::string lock;  // the lobby's password
    struct Coming {
        std::string room, password;
        int tries = 0;
        Clock::time_point next;
    };
    std::optional<Coming> coming;  // the leader's lobby is looked for
    bool led = false;              // `entering` is that one
    // After a lost connection
    std::string again, againRoom;
    std::vector<std::string> againNames;
    bool againKept = false;
    std::chrono::seconds wait{};
    Clock::time_point next;
    // Only move requests and replies under this lock.
    using Job = std::function<void()>;
    std::mutex mutex;
    std::condition_variable wake, ended;
    std::deque<Job> requests, replies;
    std::optional<Listing> update;
    Seen seen;
    std::atomic<bool> stop = false;
    bool done = false;
    std::thread worker;
    Journal journal{[](const std::string& words) { log::line(("net: " + words).c_str()); }};  // menu thread
    NewsDesk board;
    Desk desk;  // the last one, so that it is gone before what its errands use

    Impl(Config from, const Disc& data, shell::RunOptions& options, bool original)
        : config(ready(std::move(from))), disc(data), hidden(options.hidden), board(config.server, config.news), desk(config.server) {
        page.defaults.version = config.server.version;
        page.defaults.content = disc.hasLaterWeapons() && !original ? "ps2" : "xbox";
        page.installed = disc.hasLaterWeapons() ? "ps2" : "xbox";
        page.edition = disc.layout() == pita::Layout::HD ? "ps3" : disc.layout() == pita::Layout::Xbox ? "xbox" : "ps2";
        page.phone = config.server.platform == "Android";
        own = page.defaults;
        own.content = page.installed;
        page.guestAllowed = !config.guests.empty();
        page.resume = [this] { submit([this] {
            if (client || !again.empty()) return refresh();
            auto key = platform::deviceLogin(config.server.pin);
            if (key.empty()) return finish({});
            signIn({}, key, false, true);
        }); };
        page.wish = [this](Wish wish) {
            std::lock_guard guard(mutex);
            requests.emplace_back([this, wish = std::move(wish)] { if (party) party->wish(wish); });
            wake.notify_one();
        };
        page.signIn = [this](std::string name, std::string password, bool create, bool remember) {
            submit([this, name = std::move(name), secret = std::move(password), create, remember] {
                signIn(name, secret, create, remember);
            });
        };
        page.guest = [this] { submit([this] {
            find();
            login = {0, {}, config.guests + std::to_string(randomPeer())};
            open();
        }); };
        page.sync = [this](shell::Directory::Progress progress) {
            if (!page.signedIn || page.syncing) return;
            page.syncing = desk.ask(player, [this, whose = player, progress = std::move(progress)](const Server& server, std::string_view key) mutable {
                uint8_t status = 1;
                try {
                    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
                    status = syncRecord(server, key, progress.record);
                    if (!status) status = syncBook(server, key, progress.book, now);
                } catch (const std::exception&) {}
                answer(whose, [this, status, progress = std::move(progress)]() mutable {
                    page.syncing = false;
                    if (status) return void(page.issue = "spy_sync");
                    page.received = std::move(progress);
                    if (hidden) log::line("online profile merged");
                });
                return status;
            });
        };
        page.doing = [this](Doing now) { desk.doing(std::move(now)); };
        page.lookUp = [this] {
            const auto now = Clock::now();
            // The chat has just said that somebody goes somewhere: his report is there some seconds later
            if (moved && now >= *moved + 6s) moved.reset(), nextLook = std::min(nextLook, looked + 5s);
            if (now < nextLook || !page.signedIn) return;
            looked = now, nextLook = now + 30s;
            if (!page.connected && !page.busy) {
                std::lock_guard guard(mutex);
                requests.emplace_back([this] { hosts(); });
            }
            desk.ask(player, [this, whose = player](const Server& server, std::string_view key) {
                Card mine;
                Privacy choice{};
                std::vector<Card> found;
                uint8_t status = card(server, key, mine);
                if (!status) status = privacy(server, key, {}, choice);
                if (!status) status = friends(server, key, found);
                if (!status) answer(whose, [this, mine = std::move(mine), choice, found = std::move(found)]() mutable {
                    page.own = std::move(mine);
                    page.privacy = choice;
                    page.cards.clear();
                    for (auto& one : found) page.cards.emplace(one.id, std::move(one));
                    if (hidden) log::print("online cards %zu, %d play", page.cards.size(), int(std::ranges::count_if(page.cards, [](const auto& one) {
                        return one.second.here() && one.second.state == Card::State::Match && !one.second.place.empty();
                    })));
                });
                return status;
            });
        };
        page.setPrivacy = [this](Privacy choice) {
            page.privacy = choice;  // the answer puts it right if it did not arrive
            desk.ask(player, [this, whose = player, choice](const Server& server, std::string_view key) {
                Privacy now{};
                const uint8_t status = privacy(server, key, choice, now);
                if (!status) answer(whose, [this, now] { page.privacy = now; });
                return status;
            });
        };
        page.setAvatar = [this](uint8_t number) {
            desk.ask(player, [this, whose = player, number](const Server& server, std::string_view key) {
                uint8_t now = 0;
                const uint8_t status = avatar(server, key, number, now);
                if (!status) answer(whose, [this, now] { page.avatar = now; if (hidden) log::print("online avatar %d", int(now)); });
                return status;
            });
        };
        page.readNews = [this](bool match) {
            using Often = NewsDesk::Often;
            board.seen(match ? Often::Match : page.user.empty() ? Often::Once : Often::Menus);
        };
        page.signOut = [this] { submit([this] {
            const bool removed = !kept || platform::keepDeviceLogin(config.server.pin, {});
            disconnect(true);
            post([this, removed] {
                reset();
                if (!removed) page.issue = "spy_storage";
                if (hidden) log::line("online signed out");
            });
        }); };
        page.refresh = [this] { submit([this] { refresh(); }); };
        page.host = [this](lobby::Settings settings, std::string password) {
            submit([this, settings = std::move(settings), password = std::move(password)] {
                if (!client) return finish("spy_failed");
                lobby::State room;
                room.settings = settings;
                room.members.push_back(member());
                if (password.find(' ') != password.npos) return finish("spy_password");
                client->host(listing(room), password);
                lock = password;
                coming.reset(), led = false;
                entering = settings;
                joining.clear();
            });
        };
        page.join = [this](Listing game, std::string password) {
            submit([this, game = std::move(game), password = std::move(password)] {
                if (!client) return finish("spy_failed");
                try {
                    if (password.find(' ') != password.npos) return finish("spy_password");
                    client->join(game, own, page.edition, page.phone, password);
                    lock = password;
                    coming.reset(), led = false;
                } catch (const Refused& error) {
                    return finish(issue(error.reason));
                } catch (const std::invalid_argument&) {
                    return finish("online_failed");
                }
                entering = own;
                joining = game.host;
                joinDeadline = Clock::now() + 20s;
            });
        };
        page.leave = [this] {
            journal.left({}, Clock::now());
            closeRoom();
            submit([this] {
                transport.reset();
                entering.reset();
                coming.reset();
                if (!client) return finish("spy_failed");
                if (party) party->stayed();
                client->leave();
                refresh();
            });
        };
        options.directory = &page;
        options.poll = [this](uint64_t) { poll(); };
        // Whoever stays signed in can be invited from the start of the program on, a match alone is reported, too, and what was won without a
        // network arrives
        requests.emplace_back([this] {
            again = platform::deviceLogin(config.server.pin);
            againKept = true;
            if (!again.empty()) openDesk(again);
        });
        worker = std::thread([this] { run(); });
    }

    ~Impl() {
        {
            std::lock_guard guard(mutex);
            stop = true;
        }
        desk.stop(), board.stop();
        wake.notify_one();
        // Time for the goodbyes, but nobody waits for a server that doesn't answer
        const auto until = Clock::now() + 1500ms;
        {
            std::unique_lock guard(mutex);
            ended.wait_until(guard, until, [&] { return done; });
        }
        desk.wait(until);
        platform::Tcp::giveUp = true;
        worker.join();
    }

    void post(Job job) {
        std::lock_guard guard(mutex);
        replies.push_back(std::move(job));
    }
    void submit(Job job) {
        if (page.busy) return;
        page.busy = true;
        page.lost = false;
        page.issue.clear();
        std::lock_guard guard(mutex);
        requests.push_back(std::move(job));
        wake.notify_one();
    }
    void finish(std::string error) {
        post([this, error] { page.busy = false; page.issue = error; if (hidden && !error.empty()) log::line(error.c_str()); });
    }
    void closeRoom() {
        page.connected = nullptr;
        service.reset();
        bridge.reset();
        reported = 0;
        lastPhase.reset();
        keeping.reset();
        reportedHeld = 0, lastSeen = Phase::Joining;
        std::lock_guard guard(mutex);
        update.reset();
        seen = {};
    }
    void reset() {
        closeRoom();
        page.signedIn = desk.isOpen() && !page.account.empty();
        if (!page.signedIn) noAccount();
        page.lost = page.called = false;
        page.company = {};
        page.profile.clear();
        page.user.clear();
        page.games.clear();
        page.busy = false;
    }
    // Of the account, as soon as the server or this player ends the sign-in
    void noAccount() {
        page.signedIn = page.syncing = false;
        page.received.reset();
        page.account.clear();
        page.own.reset(), page.privacy.reset(), page.avatar.reset();
        page.cards.clear();
        nextLook = nextWho = {};
    }
    // Of the worker. The pages learn a moment later whose turn it is; what was asked for before counts no longer then
    void openDesk(const std::string& key) {
        if (const auto number = desk.open(key)) post([this, number] { noAccount(), player = *number; });
    }
    void answer(uint32_t whose, Job apply) {
        post([this, whose, apply = std::move(apply)]() mutable { if (whose == player) apply(); });
    }
    // Whose key it is. Without a network the question comes again
    void who() {
        if (page.avatar || !desk.isOpen() || Clock::now() < nextWho) return;
        nextWho = Clock::now() + 60s;
        desk.ask(player, [this, whose = player](const Server& server, std::string_view device) {
            Card mine;
            uint8_t number = 0;
            uint8_t status = card(server, device, mine);
            if (!status) status = avatar(server, device, {}, number);
            if (!status) answer(whose, [this, mine = std::move(mine), number] {
                page.account = mine.name;
                page.own = mine;
                page.avatar = number;
                page.signedIn = true;
                if (hidden) log::print("online account %s", page.account.c_str());
            });
            return status;
        });
    }
    void refresh() {
        if (!client && !again.empty()) {
            const std::string problem = reconnect();
            if (!client) {
                post([this, problem, more = !again.empty()] {
                    page.lost = more;
                    if (hidden) log::print("online connection failed %s", problem.c_str());
                });
                return finish(problem);
            }
        }
        if (!client) return finish("spy_failed");
        digest();
        auto games = client->list();
        post([this, games = std::move(games)]() mutable {
            page.games = std::move(games);
            page.busy = false;
            if (hidden) log::print("online browser %zu", page.games.size());
        });
    }
    // The list without being asked, for the lobbies of the friends
    void hosts() {
        if (!client || transport || entering || coming) return;
        try {
            post([this, games = client->list()]() mutable { if (!page.busy && !page.connected) page.games = std::move(games); });
        } catch (const std::exception&) {}  // they are there again the next time
    }
    void signIn(const std::string& name, const std::string& password, bool create, bool remember) {
        find();
        const auto& s = config.server;
        if (create) {
            auto created = account(s, Operation::Create, name, password);
            if (created.status) return outdated(created), finish(issue(created.status));
        }
        login = account(s, name.empty() ? Operation::SignIn : Operation::Remember, name, password);
        if (login.status) {
            if (name.empty() && login.status == 2) platform::keepDeviceLogin(s.pin, {}), desk.close();
            outdated(login);
            return finish(issue(login.status));
        }
        if (name.empty()) login.device = password;
        openDesk(login.device);
        kept = remember && (name.empty() || platform::keepDeviceLogin(s.pin, login.device));
        if (remember && !kept) post([this] { page.issue = "spy_storage"; });
        open();
    }
    // The server has refused this version. The news say so as well, a little later
    void outdated(const Account& answer) {
        if (answer.status != 10) return;
        post([this, wanted = answer.newest.empty() ? answer.minimum : answer.newest] {
            page.news.newest = wanted;
            page.news.update = Clock::now();
        });
    }
    void read(const News& news) {
        const auto at = [now = Clock::now()](const std::optional<uint32_t>& seconds) { return seconds ? std::optional(now + std::chrono::seconds(*seconds)) : std::nullopt; };
        page.news = {news.text, news.newest, at(news.restart), at(news.update)};
        if (hidden) log::print("online news restart %d, newest %s, update %d: %s", news.restart ? static_cast<int>(*news.restart) : -1, news.newest.empty() ? "-" : news.newest.c_str(),
                               news.update ? static_cast<int>(*news.update) : -1, news.text.c_str());
    }
    // Of the arenas, which tells hosts what is installed here
    void digest() {
        if (own.hash.empty()) {
            const bool later = page.installed != "xbox";
            world::StateHash hash;
            auto arenas = readArenas(disc);
            if (arenas.empty()) throw std::runtime_error("No arenas");
            for (const auto until = Clock::now() + config.reading; Clock::now() < until && !stop;) std::this_thread::sleep_for(20ms);
            for (const auto& arena : arenas) {
                if (stop) throw std::runtime_error("The program ends");
                if (!later && match::isBossBash(arena.world, arena.place)) continue;
                hash.add(arena.level);
                addContent(hash, disc.level(arena.level, later ? ArenaContent::Later : ArenaContent::Xbox));
            }
            own.arena = arenas.front().level;
            own.hash = std::to_string(hash.value());
            post([this, first = own.arena, digest = own.hash] {
                page.defaults.arena = first;
                page.defaults.hash = digest;
            });
        }
    }
    void open() {
        connect();  // the server lets a sign-in into the chat for a minute only; to read all arenas (refresh) may take a slow machine longer
        refresh();
    }
    void connect() {
        udp = std::make_unique<Udp>(randomPeer());
        client = std::make_unique<Client>(config.server, login, *udp, config.relay);
        party.emplace(mate(), !login.device.empty());
        if (!againRoom.empty()) party->restore(againRoom, std::move(againNames), milliseconds());
        again.clear(), againRoom.clear(), againNames.clear();
        wait = 0s;
        post([this, name = login.name, authenticated = !login.device.empty()] {
            page.user = name;
            if (authenticated) page.account = name, page.signedIn = true;
            if (page.issue == "spy_lost" || page.issue == "spy_failed") page.issue.clear();
            if (std::exchange(page.lost, false)) page.refresh();  // somebody looks at the list
        });
    }
    // The key of the lost connection, or the one that was kept. The server may be away for a while
    std::string reconnect() {
        wait = std::clamp<std::chrono::seconds>(wait * 2, 2s, 60s);
        next = Clock::now() + wait;
        const std::string key = again;
        try {
            find();
            login = account(config.server, Operation::SignIn, {}, key);
            if (login.status == 2 || login.status == 6 || login.status == 9 || login.status == 10) {
                // It will not get better by itself
                if (login.status == 2 && againKept) platform::keepDeviceLogin(config.server.pin, {});
                if (login.status == 2) desk.close();
                outdated(login);
                again.clear(), againRoom.clear(), againNames.clear();
                post([this, problem = issue(login.status)] {
                    const bool busy = page.busy;
                    if (page.lost || !page.user.empty()) reset(), page.issue = problem;
                    page.busy = busy;
                });
                return issue(std::exchange(login, {}).status);
            }
            if (login.status) return issue(login.status);
            login.device = key;
            kept = againKept;
            openDesk(key);
            connect();
            if (hidden) log::print("online connected again");
            log::line("net: connected to the server again");
            return {};
        } catch (const std::exception&) {
            party.reset(), client.reset(), udp.reset();
            forget();
            return "spy_failed";
        }
    }
    static uint64_t milliseconds() {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
    }
    Mate mate() const {
        Mate me;
        me.name = login.name, me.avatar = picture, me.version = config.server.version, me.content = page.installed, me.edition = page.edition;
        me.hash = own.hash, me.phone = page.phone;
        return me;
    }
    void disconnect(bool revoke) {
        transport.reset();
        entering.reset();
        coming.reset();
        party.reset(), told = {}, toldKept.reset();
        if (client) try { client->leave(); } catch (const std::exception&) {}
        client.reset();
        udp.reset();
        if (revoke || !kept) desk.close();
        if ((revoke || !kept) && !login.device.empty()) {
            try { account(config.server, Operation::Forget, {}, login.device); }
            catch (const std::exception&) {}
        }
        login = {};
        kept = false;
    }
    lobby::Member member() const {
        return {udp->link().self(), login.name, {{login.name}}, page.phone, false, page.edition, false, page.installed};
    }
    // The party hears the chat and says where its members go
    void gather(const std::vector<ChatLine>& lines, uint64_t now) {
        if (!party) return;
        for (const auto& line : lines) party->overhear(line, now);
        for (const auto& line : client->chat().replies()) party->hear(line, now);
        party->installed(mate());
        party->away(away);
        Whereabouts where;
        const auto& members = client->chat().members();
        if (transport && !client->room().empty() && !members.empty()) {
            std::lock_guard guard(mutex);
            where.room = client->room(), where.password = lock, where.members = members;
            where.hosting = members.front() == login.name;
            where.settled = seen.inside && (!where.hosting || client->listed());
            where.playing = seen.playing;
            where.players = seen.players, where.capacity = seen.capacity, where.groups = seen.groups;
        }
        party->think(where, now);
        // Whoever is about to be led into a lobby has read the arenas by then: the host keeps the place for half a minute
        if (party->company().inviting() || !party->company().mates.empty()) digest();
        if (auto order = party->order()) {
            if (order->kind == Party::Order::Kind::Come) coming = Coming{order->room, order->password, 0, Clock::now()};
            else exitRoom("");
        }
        if (coming && Clock::now() >= coming->next) come();
        for (const auto& line : party->speak(now)) client->chat().send(line);
        std::optional<Kept> keep;
        if (where.hosting) keep = Kept{party->held(), party->groups()};
        if (party->company() == told && keep == toldKept) return;
        told = party->company(), toldKept = keep;
        post([this, company = told, keep = std::move(keep)]() mutable {
            if (hidden) tell(page.company, company);
            if (company.friends != page.company.friends || company.mates != page.company.mates) moved = Clock::now();
            page.company = std::move(company);
            keeping = std::move(keep);
        });
    }
    static void tell(const Company& old, const Company& now) {
        std::string names;
        for (const auto& m : now.mates) names += " " + m.name + ":" + std::to_string(static_cast<int>(m.stand));
        if (now.mates != old.mates) log::print("online party %zu%s", now.mates.size(), names.c_str());
        if (now.notes != old.notes) log::print("online note %s %s", now.note.c_str(), now.about.c_str());
        if (now.friends != old.friends) log::print("online friends %zu%s", now.friends.size(), now.inviting() ? ", invited" : "");
    }
    // Into the leader's lobby. The list may not have it yet, and counts the places that are kept for us as taken
    void come() {
        const Coming to = *coming;
        const auto refused = [&](const std::string& problem) {
            coming.reset();
            party->refused();
            post([this] { closeRoom(); });
            finish(problem);
        };
        if (!to.tries) {
            transport.reset(), entering.reset();
            client->leave();
            post([this] {
                closeRoom();
                page.busy = page.called = true;
                page.issue.clear();
            });
        }
        digest();
        auto games = client->list();
        const auto found = std::ranges::find(games, to.room, &Listing::room);
        if (found == games.end()) {
            if (to.tries >= 5) return refused("spy_changed");
            ++coming->tries, coming->next = Clock::now() + 1500ms;
            return;
        }
        found->players = 0;
        try {
            client->join(*found, own, page.edition, page.phone, to.password);
        } catch (const Refused& error) {
            return refused(issue(error.reason));
        } catch (const std::invalid_argument&) {
            return refused("spy_content");
        }
        coming.reset();
        lock = to.password;
        entering = own, joining = found->host, joinDeadline = Clock::now() + 20s;
        led = true;
    }
    void tick() {
        const auto ms = milliseconds();
        try {
            gather(client->poll(ms), ms);
        } catch (const Refused& error) {
            if (error.reason != Refused::Timeout && error.reason != Refused::Removed) throw;
            if (party && error.reason == Refused::Removed) party->refused();
            return exitRoom(issue(error.reason));
        }
        // A guest may lose only the game route. Staging TCP still works and
        // otherwise both the guest and the host keep the seat indefinitely.
        const auto& order = client->chat().members();
        if (transport && !order.empty() && order.front() != login.name) {
            for (const auto& [peer, name] : client->connected())
                if (name == order.front() && udp->link().state(peer) == State::TimedOut)
                    return exitRoom("spy_timeout");
        }
        if (hidden) {
            if (client->listed() && !announced) log::line("online listed");
            announced = client->listed();
            size_t count = 0;
            for (auto& [id, _] : client->connected()) count += udp->direct(id);
            if (count != direct || routes != client->connected().size()) {
                direct = count;
                routes = client->connected().size();
                log::print("online direct %zu, relay %zu", direct, routes - direct);
            }
        }
        if (entering) {
            Peer host = udp->link().self();
            if (!joining.empty()) {
                auto found = std::find_if(client->connected().begin(), client->connected().end(),
                    [&](auto& p) { return p.second == joining; });
                if (found == client->connected().end()) {
                    if (Clock::now() >= joinDeadline || client->chat().members().empty() ||
                        client->chat().members().front() != joining) {
                        entering.reset();
                        client->leave();
                        if (std::exchange(led, false)) party->refused();
                        finish(Clock::now() >= joinDeadline ? "spy_timeout" : "spy_changed");
                    }
                    return;
                }
                host = found->first;
            }
            transport = std::make_shared<Bridge>(udp->link().self());
            transport->pump(*client, *udp);
            post([this, connection = transport, host, me = member(), settings = *entering] {
                bridge = connection;
                service = std::make_unique<Service>(*bridge, host, me, settings);
                page.connected = service.get();
                page.busy = false;
            });
            entering.reset();
        }
        if (transport) transport->pump(*client, *udp);
    }

    // The problem's text, or none when the party goes back
    void exitRoom(std::string problem) {
        transport.reset();
        entering.reset();
        client->leave();
        post([this, problem = std::move(problem)] {
            journal.left(problem, Clock::now());
            closeRoom();
            page.busy = false;
            page.issue = problem;
            if (hidden) log::print("online left room %s", problem.c_str());
        });
    }

    // The server's address, asked again after every failure: it may have moved
    void find() {
        locate(config.server, stop);
    }
    void forget() {
        if (!config.server.host.empty()) config.server.ip = 0;
    }

    void failed(const std::string& problem, bool lost) {
        if (client && !login.device.empty() && lost) {
            // Try again by itself, with the same key and into the same party
            again = login.device, againKept = kept, againRoom = party ? party->room() : std::string();
            againNames = party ? party->names() : std::vector<std::string>();
            wait = 0s, next = Clock::now() + 1s;
            transport.reset(), entering.reset(), coming.reset();
            party.reset(), client.reset(), udp.reset();
            told = {}, toldKept.reset();
            forget();
            return post([this] {
                journal.left("the server is not heard any more", Clock::now());
                closeRoom();
                page.busy = false, page.lost = true;
                page.company = {};
                page.games.clear();
                page.issue = "spy_lost";
                if (hidden) log::line("online connection lost");
            });
        }
        disconnect(false);
        forget();
        post([this, problem, signsIn = lost && !platform::deviceLogin(config.server.pin).empty()] {
            journal.left(problem, Clock::now());
            reset();
            page.issue = problem;
            page.lost = signsIn;
            if (hidden) log::print("online connection failed %s", problem.c_str());
        });
    }

    void run() {
        for (;;) {
            Job job;
            std::optional<Listing> report;
            {
                std::unique_lock guard(mutex);
                wake.wait_for(guard, transport || entering ? 3ms : 200ms, [&] { return stop || !requests.empty() || update; });
                if (stop && requests.empty()) break;
                if (!requests.empty()) {
                    job = std::move(requests.front());
                    requests.pop_front();
                }
                report = std::exchange(update, {});
            }
            try {
                if (job) job();
                if (!client && !again.empty() && Clock::now() >= next) reconnect();
                if (client) tick();
                if (report && transport && !client->chat().members().empty() && client->chat().members().front() == login.name)
                    client->update(std::move(*report));
            } catch (const Refused& error) {
                failed(issue(error.reason), false);
            } catch (const std::exception&) {
                failed(client ? "spy_lost" : "spy_failed", true);
            }
        }
        disconnect(false);
        std::lock_guard guard(mutex);
        done = true;
        ended.notify_one();
    }
    void poll() {
        std::deque<Job> pending;
        {
            std::lock_guard guard(mutex);
            pending.swap(replies);
        }
        for (auto& apply : pending) apply();
        if (const auto news = board.take()) read(*news);
        if (page.signedIn && !desk.isOpen()) noAccount();
        who();
        picture = page.avatar.value_or(avatars::kUsual), away = page.elsewhere;
        if (std::exchange(signedIn, !page.user.empty()) == page.user.empty()) log::line(page.user.empty() ? "net: signed out" : "net: signed in");
        if (!service) return;
        bridge->pull();
        auto& peers = bridge->current;
        service->staging(peers.names, peers.order);
        const auto& state = service->state();
        std::optional<Journal::Match> match;
        if (const auto* timeline = service->timeline()) match = {*service->health(), timeline->steps() + service->health()->ahead, timeline->result().over};
        journal.look(state, peers.routes, match, Clock::now());
        std::vector<Peer> gone;
        for (auto& m : state.room.members)
            if (std::find(peers.order.begin(), peers.order.end(), m.account) == peers.order.end()) gone.push_back(m.peer);
        for (auto peer : gone) service->departed(peer);
        if (state.hosting() && keeping) service->company(keeping->held, keeping->groups);
        Seen look;
        look.inside = state.phase != Phase::Joining && state.phase != Phase::Failed;
        look.playing = state.phase == Phase::Loading || state.phase == Phase::Playing;
        look.players = static_cast<unsigned>(state.room.players()), look.capacity = state.room.settings.capacity;
        for (const auto& name : peers.order)  // who is on the way in needs a place as well
            look.players += std::ranges::find(state.room.members, name, &lobby::Member::account) == state.room.members.end();
        for (const auto& m : state.room.members)
            if (m.group) look.groups[m.account] = m.group;
        const bool refused = state.phase == Phase::Failed && lastSeen != Phase::Failed;
        lastSeen = state.phase;
        {
            std::lock_guard guard(mutex);
            seen = std::move(look);
            if (refused) requests.emplace_back([this] { if (party) party->refused(); });
        }
        const size_t held = state.hosting() && keeping ? keeping->held.size() : 0;
        if (state.hosting() && (state.room.revision != reported || held != reportedHeld)) {
            reported = state.room.revision, reportedHeld = held;
            auto game = listing(state.room);
            game.players = static_cast<unsigned>(std::min<size_t>(game.players + held, game.capacity));
            std::lock_guard guard(mutex);
            update = std::move(game);
        }
        if (hidden) {
            const auto& r = state.room.settings;
            const auto now = r.content + " " + r.arena + (r.rules.overdrive() ? " overdrive" : " xbox");
            if (std::exchange(lastRoom, now) != now) log::print("online room %s", now.c_str());
        }
        if (hidden && state.phase == Phase::Playing && service->timeline() && Clock::now() >= nextScores) {
            nextScores = Clock::now() + 60s;
            std::string line = "online scores";
            for (const auto& row : service->timeline()->result().standings) line += " " + std::to_string(row.score);
            log::line(line.c_str());
        }
        if (hidden && (lastPhase != state.phase || lastHost != state.host || lastPlayers != state.room.players())) {
            lastHost = state.host;
            lastPlayers = state.room.players();
            log::print("online phase %d, players %zu, host %d", int(state.phase), state.room.players(), int(state.hosting()));
            if (state.phase == Phase::Playing)
                log::print("online mode %d, following %d", int(state.setup.mode), int(state.following));
            if (state.phase == Phase::Playing && lastPhase != state.phase && state.setup.teams()) tellTeams(state);
            if (state.phase != lastPhase && state.phase == Phase::Results && state.result.winner)
                log::print("online winner %zu", *state.result.winner);
            if (state.phase != lastPhase && state.phase == Phase::Results) state.table.levels() ? tellTable(state) : tellResult(state);
            lastPhase = state.phase;
        }
    }
    // For tests that compare several programs
    static void tellTeams(const PageState& state) {
        std::string who;
        for (const auto& p : state.setup.players) who += " " + p.name + "=" + std::to_string(p.team);
        log::print("online teams %d:%s", int(state.setup.teamCount), who.c_str());
    }
    static void tellResult(const PageState& state) {
        std::string places;
        for (const auto& s : state.result.standings) places += " " + std::to_string(s.place + 1) + ":" + std::to_string(s.team) + "=" + std::to_string(s.score);
        log::print("online result:%s", places.c_str());
    }
    static void tellTable(const PageState& state) {
        std::string places;
        for (const auto& p : state.table.ranking()) {
            const auto& tally = state.table.teams.empty() ? static_cast<const match::Tournament::Tally&>(state.table.entrants[p.index]) : state.table.teams[p.index];
            places += " " + std::to_string(p.place + 1) + ":" + std::to_string(p.index) + "=" + std::to_string(tally.total()) + "+" + std::to_string(tally.last());
        }
        log::print("online tournament %zu in %s, goes on %d:%s", state.table.levels(), state.setup.level.c_str(), int(state.goesOn), places.c_str());
    }
};

DirectoryOwner::DirectoryOwner(const Config& config, const Disc& disc, shell::RunOptions& options, bool original)
    : impl(std::make_unique<Impl>(config, disc, options, original)) {}
DirectoryOwner::~DirectoryOwner() = default;
}  // namespace rerun::online::spy
