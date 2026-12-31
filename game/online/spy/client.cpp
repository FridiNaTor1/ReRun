#include "online/spy/client.h"

#include <algorithm>
#include <charconv>
#include <stdexcept>

#include "match/match.h"

namespace rerun::online::spy {
namespace {
using platform::Address;
using platform::Datagram;
using platform::DatagramSocket;
constexpr auto magic = net::kNatMagic;
constexpr auto cookieMagic = magic.substr(0, 6);
constexpr std::string_view kOffer = "!rerun-route ", kReconnect = "!rerun-rejoin ";

std::string endpoint(Address address) {
    return {char(address.ip >> 24), char(address.ip >> 16), char(address.ip >> 8), char(address.ip),
            char(address.port >> 8), char(address.port)};
}

Address readAddress(std::string_view data) {
    Address result;
    for (size_t i = 0; i < 4; ++i) result.ip = result.ip << 8 | uint8_t(data[i]);
    result.port = uint16_t(uint8_t(data[4])) << 8 | uint8_t(data[5]);
    return result;
}

struct Negotiation {
    std::unique_ptr<net::Relay> keys;
    Address candidate;
    std::optional<uint64_t> start;
    uint64_t next = 0;
    std::string partner;
    bool acknowledged[3]{};
};

}  // namespace

struct Client::Impl {
    Server server;
    std::string name;
    Udp& udp;
    bool relayOnly;
    Chat chat;
    Address master, nat, local;
    DatagramSocket control;
    std::unique_ptr<platform::Tcp> directory;
    std::string instance, joinRequest;
    Listing game;
    bool listed = false;
    uint64_t now = 0, nextReport = 0, nextKeep = 0, nextJoin = 0, nextOffer = 0;
    std::map<std::string, Negotiation> pending;
    std::map<std::string, uint64_t> used;
    struct Offer { std::string name; Peer id; };
    std::map<std::string, Offer> offers;
    std::map<Peer, std::string> connected;

    Impl(Server config, const Account& login, Udp& transport, bool force)
        : server(std::move(config)), name(login.name), udp(transport), relayOnly(force), chat(server, login),
          master{server.ip, server.master}, nat{server.ip, server.nat}, local(udp.socket().localFor(nat)) {}

    bool member(const std::string& who) const {
        auto& members = chat.members();
        return std::find(members.begin(), members.end(), who) != members.end();
    }

    void begin(const std::string& cookie) {
        if (used.contains(cookie) || pending.size() >= match::kMaxPlayers || used.size() >= 1024) return;
        used.emplace(cookie, now + 120000);
        pending.emplace(cookie, Negotiation{std::make_unique<net::Relay>(!instance.empty(), cookie)});
    }

    void offer(const ChatLine& line) {
        if (instance.empty() && line.from != game.host) return;
        auto text = std::string_view(line.text).substr(kOffer.size());
        if (text.size() < 66 || text[64] != ' ' || !member(line.from) || offers.size() >= 256) return;
        Peer id;
        auto [end, ec] = std::from_chars(text.data() + 65, text.data() + text.size(), id);
        if (ec != std::errc{} || end != text.data() + text.size() || id == udp.link().self()) return;
        offers.try_emplace(std::string(text.substr(0, 64)), Offer{line.from, id});
    }

    void changeHost() {
        if (game.room.empty() || chat.members().empty() || game.host == chat.members().front()) return;
        // The staging room survives. Keep its password and ordering. The new host
        // publishes current settings through update once its lobby has taken over.
        game.host = chat.members().front();
        pending.clear();
        offers.clear();
        joinRequest.clear();
        if (game.host == name) {
            instance = nonce(4);
            nextReport = nextKeep = UINT64_MAX;
        } else {
            auto cookie = nonce(4);
            chat.say(std::string(kReconnect) + hex(cookie));
            begin(cookie);
        }
    }

    void reconnect(const ChatLine& line) {
        if (instance.empty() || !member(line.from) || line.text.size() != kReconnect.size() + 8) return;
        std::string cookie;
        for (size_t i = kReconnect.size(); i < line.text.size(); i += 2) {
            auto first = line.text.data() + i;
            unsigned value;
            auto [end, ec] = std::from_chars(first, first + 2, value, 16);
            if (ec != std::errc{} || end != first + 2) return;
            cookie += char(value);
        }
        begin(cookie);
    }

    void reportGame() {
        udp.socket().send(master, report(game, instance, local, false));
        nextReport = now + 2000;
        nextKeep = now + 20000;
    }

    void incoming(const Datagram& packet, bool second) {
        const std::string_view data = packet.bytes;
        if (!second && !instance.empty() && packet.from == master && data.size() >= 7 && data.substr(3, 4) == instance) {
            if (data.starts_with("\xfe\xfd\x01") && data.size() >= 9 && data.size() <= 72 && !data.back())
                udp.socket().send(master, char(1) + instance + qrResponse(packet.bytes.substr(7, data.size() - 8), server.titleKey) + char(0));
            if (data.starts_with("\xfe\xfd\x0a")) {
                listed = true;
                nextReport = now + 60000;
            }
            if (data.starts_with("\xfe\xfd\x06") && data.size() >= 21 && data.substr(11, 6) == cookieMagic) {
                udp.socket().send(master, char(7) + instance + packet.bytes.substr(7, 4));
                if (chat.members().size() > connected.size() + 1) begin(packet.bytes.substr(17, 4));
            }
            return;
        }
        if (packet.from != nat || data.size() < 12 || !data.starts_with(magic)) return;
        auto it = pending.find(packet.bytes.substr(8, 4));
        if (it == pending.end()) return;
        auto& n = it->second;
        if (data[7] == 1 && data.size() >= 21 && uint8_t(data[12]) < 3 && (data[12] != 0) == second)
            n.acknowledged[uint8_t(data[12])] = true;
        if (second && data[7] == 5 && data.size() >= 20 && !n.candidate.unicast()) {
            n.candidate = readAddress(data.substr(12, 6));
            n.next = now;
        }
        if (!second && n.keys->accept(data)) n.partner = hex(data.substr(53, 32));
    }

    void tick() {
        if (!instance.empty()) {
            if (now >= nextReport) reportGame();
            if (now >= nextKeep) {
                udp.socket().send(master, char(8) + instance);
                nextKeep = now + 20000;
            }
        }
        std::erase_if(used, [&](const auto& item) { return item.second <= now; });
        for (auto it = pending.begin(); it != pending.end();) {
            auto& [cookie, n] = *it;
            auto known = offers.find(n.partner);
            if (!n.start) {
                // Stay under chat's 20 lines/s even when a whole room changes host.
                if (now < nextOffer) {
                    ++it;
                    continue;
                }
                nextOffer = now + 60;
                n.start = now;
                // Bind the partner's READY public key to a signed-in staging member.
                chat.say(std::string(kOffer) + hex(n.keys->request().substr(14, 32)) + " " + std::to_string(udp.link().self()));
            }
            if (now - *n.start >= 15000) {
                it = pending.erase(it);
                if (instance.empty()) throw Refused(Refused::Timeout, "WarriorSpy negotiation timed out");
                continue;
            }
            if (known != offers.end() && n.candidate.unicast()) {
                auto [who, peer] = known->second;
                if (member(who) && (!instance.empty() || who == game.host) && !connected.contains(peer) &&
                    std::none_of(connected.begin(), connected.end(), [&](auto& entry) { return entry.second == who; }) &&
                    udp.add(peer, nat, std::move(n.keys))) {
                    connected.emplace(peer, who);
                    if (!relayOnly) udp.probe(peer, n.candidate, now);
                }
                offers.erase(known);
                it = pending.erase(it);
                continue;
            }
            if (now >= n.next) {
                if (!n.candidate.unicast()) {
                    for (int i = 0; i < 3; ++i) {
                        if (n.acknowledged[i] && i != 1) continue;
                        auto init = std::string(magic) + char(0) + cookie + char(i) + char(!instance.empty()) + char(1);
                        init += endpoint(i == 2 ? local : Address{local.ip, 0}) + "rerun" + char(0);
                        (i ? control : udp.socket()).send(nat, init);
                    }
                    if (instance.empty() && !joinRequest.empty() && now >= nextJoin) {
                        directory->write(joinRequest);
                        nextJoin = now + 2000;
                    }
                } else if (n.partner.empty()) udp.socket().send(nat, n.keys->request());
                n.next = now + 500;
            }
            ++it;
        }
    }
};

Client::Client(Server server, const Account& login, Udp& udp, bool relayOnly)
    : impl(std::make_unique<Impl>(std::move(server), login, udp, relayOnly)) {}

Client::~Client() = default;
Chat& Client::chat() { return impl->chat; }
bool Client::listed() const { return impl->listed; }
const std::map<Peer, std::string>& Client::connected() const { return impl->connected; }

const std::string& Client::room() const { return impl->game.room; }

void Client::host(Listing game, const std::string& password) {
    leave();
    auto& s = *impl;
    game.room = hex(nonce(12));
    game.host = s.name;
    game.version = s.server.version;
    game.password = !password.empty();
    s.chat.join(game.room, password, true);
    s.instance = nonce(4);
    s.game = std::move(game);
    s.reportGame();
}

void Client::update(Listing game) {
    auto& s = *impl;
    if (s.instance.empty()) throw std::logic_error("Only the host can report a game");
    game.room = s.game.room;
    game.host = s.name;
    game.version = s.server.version;
    game.password = s.game.password;
    s.game = std::move(game);
    s.reportGame();
}

std::vector<Listing> Client::list(const Filter& filter) {
    auto& s = *impl;
    s.directory = std::make_unique<platform::Tcp>(Address{s.server.ip, s.server.list});
    return browse(*s.directory, s.server.titleKey, filter);
}

void Client::join(const Listing& game, std::string_view localHash, bool phone, const std::string& password) {
    auto& s = *impl;
    if (!s.directory || !game.compatible(s.server.version, localHash, phone) || game.players >= game.capacity)
        throw std::invalid_argument("Incompatible or full lobby");
    enter(game, password);
}

void Client::enter(const Listing& game, const std::string& password) {
    auto& s = *impl;
    if (!s.directory || game.players >= game.capacity) throw std::invalid_argument("Unavailable or full lobby");
    leave();
    s.chat.join(game.room, password, false);
    if (s.chat.members().front() != game.host) {
        s.chat.leave();
        throw Refused(Refused::Changed, "Host changed");
    }
    s.game = game;
    auto cookie = nonce(4);
    s.joinRequest = std::string("\0\x13\x02", 3) + endpoint(game.address) + std::string(cookieMagic) + cookie;
    s.nextJoin = s.now;
    s.begin(cookie);
}

void Client::join(const Listing& game, const lobby::Settings& installed, std::string_view edition, bool phone, const std::string& password) {
    if (game.compatibility(impl->server.version, installed.hash, phone, installed.content, edition) != Compatibility::Ready)
        throw std::invalid_argument("Incompatible lobby content");
    enter(game, password);
}

void Client::leave() {
    auto& s = *impl;
    if (!s.instance.empty()) {
        auto packet = report(s.game, s.instance, s.local, true);
        s.udp.socket().send(s.master, packet);
        s.udp.socket().send(s.master, packet);
        s.instance.clear();
    }
    s.listed = false;
    s.game = {};
    for (auto& [peer, _] : s.connected) s.udp.remove(peer);
    s.connected.clear();
    s.offers.clear();
    s.pending.clear();
    s.chat.leave();
}

std::vector<ChatLine> Client::poll(uint64_t nowMs) {
    auto& s = *impl;
    s.now = std::max(s.now, nowMs);
    std::vector<ChatLine> messages;
    auto lines = s.chat.poll();
    s.changeHost();
    for (auto& line : lines) {
        if (line.text.starts_with(kOffer)) s.offer(line);
        else if (line.text.starts_with(kReconnect)) s.reconnect(line);
        else messages.push_back(std::move(line));
    }
    std::erase_if(s.offers, [&](const auto& item) { return !s.member(item.second.name); });
    std::erase_if(s.connected, [&](const auto& item) {
        if (s.member(item.second)) return false;
        s.udp.remove(item.first);
        return true;
    });
    s.udp.poll(s.now, [&](const auto& datagram) { s.incoming(datagram, false); });
    for (int i = 0; i < 128; ++i) {
        auto datagram = s.control.read();
        if (!datagram) break;
        s.incoming(*datagram, true);
    }
    s.tick();
    return messages;
}

}  // namespace rerun::online::spy
