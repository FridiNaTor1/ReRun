// QR2 and the directory stream from FSWLauncher fsw/network/browser.cpp.
#include "online/spy/browser.h"

#include <chrono>
#include <stdexcept>
#include "match/match.h"
#include "io/text.h"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <charconv>
#include <numeric>
#include <optional>


namespace rerun::online::spy {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Socket = platform::Tcp;

std::string nonce(size_t count) {
    std::string out(count, 0);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(out.data()), int(count)) != 1)
        throw std::runtime_error("Random source unavailable");
    return out;
}

// QR2 challenge transform 0x32ae00 and zero-filled base64 groups 0x32ad00.
std::string qrResponse(std::string challenge, const std::string& key) {
    if (key.empty() || challenge.empty() || challenge.size() > 64)
        throw std::invalid_argument("Invalid QR2 challenge");
    uint8_t box[256], x = 0, y = 0;
    std::iota(box, box+256, 0);
    for (int i = 0; i < 256; ++i) {
        y += box[i] + key[i % key.size()];
        std::swap(box[i], box[y]);
    }
    y = 0;
    for (char& c : challenge) {
        x += c + 1;
        y += box[x];
        std::swap(box[x], box[y]);
        c ^= box[uint8_t(box[x] + box[y])];
    }
    while (challenge.size() % 3) challenge += '\0';
    unsigned char out[89];
    int n = EVP_EncodeBlock(out, reinterpret_cast<const unsigned char*>(challenge.data()), int(challenge.size()));
    return {reinterpret_cast<char*>(out), size_t(n)};
}

namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("Invalid WarriorSpy server list");
}

// PAL GOACryptInit 0x341188 and GOADecryptByte 0x341298. The last plaintext
// and ciphertext both feed back into the permutation for the next byte.
struct Decoder {
    uint8_t box[256], a, b, c, plain, cipher;
    Decoder(std::string seed, const std::string& key, const std::string& salt) {
        for (size_t i = 0; i < salt.size(); ++i)
            seed[(i * uint8_t(key[i % key.size()])) % 8] ^= seed[i % 8] ^ salt[i];
        std::iota(box, box+256, 0);
        uint8_t index = 0;
        int pos = 0;
        for (int i = 255; i > 0; --i) {
            int mask = 1;
            while (mask < i) mask = 2*mask + 1;
            int pick, tries = 0;
            do {
                index = box[index] + seed[pos++];
                if (pos == 8) { pos = 0; index += 8; }
                pick = index & mask;
                if (++tries >= 12) pick %= i;
            } while (pick > i);
            std::swap(box[i], box[pick]);
        }
        a = box[1]; b = box[3]; c = box[5]; plain = box[7]; cipher = box[index];
    }
    uint8_t decode(uint8_t value) {
        b += box[a++];
        auto saved = box[cipher];
        box[cipher] = box[b];
        box[b] = box[plain];
        box[plain] = box[a];
        box[a] = saved;
        c += box[saved];
        auto index = uint8_t(box[plain] + box[cipher] + box[b]);
        plain = value ^ box[box[index]] ^ box[uint8_t(box[c] + box[a])];
        cipher = value;
        return plain;
    }
};

struct Reader {
    Socket& socket;
    std::optional<Decoder> decoder;
    std::string buffer;
    size_t pos = 0, total = 0;
    Clock::time_point deadline = Clock::now() + 60s;
    explicit Reader(Socket& sock) : socket(sock) {}
    uint8_t byte() {
        if (pos == buffer.size()) {
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
            check(ms > 0 && socket.ready(int(ms)));
            buffer = socket.read();
            total += buffer.size();
            check(total <= 4*1024*1024);
            pos = 0;
        }
        uint8_t x = buffer[pos++];
        return decoder ? decoder->decode(x) : x;
    }
    uint16_t port() {
        auto hi = byte();
        return (hi << 8) | byte();
    }
    std::string take(int n) {
        std::string out;
        while (n--) out += char(byte());
        return out;
    }
    std::string string() {
        std::string out;
        while (auto x = byte()) { check(out.size() < 1024); out += char(x); }
        return out;
    }
};
using Fields = std::map<std::string, std::string>;
Fields columns(const Listing& g) {
    return {{"hostname", g.host}, {"room", g.room}, {"version", g.version}, {"protocol", std::to_string(g.protocol)},
            {"mapname", g.arena}, {"gametype", g.mode}, {"rules", g.rules}, {"limits", g.limits}, {"off", g.weaponsOff},
            {"series", std::to_string(g.series)}, {"difficulty", std::to_string(unsigned(g.difficulty))},
            {"edition", g.edition}, {"sameedition", g.sameEditionOnly ? "1" : "0"}, {"content", g.content}, {"hash", g.hash}, {"numplayers", std::to_string(g.players)},
            {"maxplayers", std::to_string(g.capacity)}, {"computers", g.computers ? "1" : "0"}, {"bots", std::to_string(g.bots)},
            {"unique", g.unique && g.players <= lobby::kUniqueLimit ? "1" : "0"}, {"running", g.running ? "1" : "0"},
            {"password", g.password ? "1" : "0"}, {"phones", g.phones && g.capacity <= lobby::kPhoneLimit ? "1" : "0"}};
}

bool parse(Fields& f, Listing& g) {
    auto number = [&](const char* name, unsigned& out) {
        auto& s = f[name];
        auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
        return ec == std::errc{} && end == s.data() + s.size();
    };
    if (!number("protocol", g.protocol) || !number("numplayers", g.players) || !number("maxplayers", g.capacity) ||
        !g.players || g.players > g.capacity || g.capacity > match::kMaxPlayers) return false;
    g.host = f["hostname"];
    g.room = f["room"];
    g.version = f["version"];
    g.arena = f["mapname"];
    g.mode = f["gametype"];
    g.rules = f["rules"];
    g.limits = f["limits"];
    size_t minutes = 0;  // the seventh of them
    for (int i = 0; i < 6 && minutes != std::string::npos; i++)
        if (minutes = g.limits.find(',', minutes); minutes != std::string::npos) minutes++;
    if (minutes != std::string::npos) {
        const char* const from = g.limits.data() + minutes;
        if (const auto [end, ec] = std::from_chars(from, g.limits.data() + g.limits.size(), g.minutes); ec != std::errc{} || g.minutes > unsigned(match::Rules::kMostMinutes)) g.minutes = 0;
    }
    g.weaponsOff = f["off"];
    if (!number("series", g.series) || g.series > lobby::kAreas) g.series = 0;  // a list that does not know it
    if (unsigned level; number("difficulty", level) && level <= unsigned(match::Difficulty::InsaneToon)) g.difficulty = match::Difficulty(level);
    const auto& ping = f["ws_ping"];
    unsigned ms;
    const auto end = ping.data() + std::min(ping.find(' '), ping.size());
    auto parsed = std::from_chars(ping.data(), end, ms);
    if (parsed.ec == std::errc{} && parsed.ptr == end) g.pingMs = ms;
    const auto& region = f["ws_region"];
    if (region.size() <= 32 && region.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -") == region.npos)
        g.region = region;
    g.edition = f["edition"];
    g.sameEditionOnly = f["sameedition"] == "1";
    g.content = f["content"];
    g.hash = f["hash"];
    g.computers = f["computers"] == "1";
    if (!number("bots", g.bots) || g.bots > match::kMaxPlayers) g.bots = 0;
    g.unique = f["unique"] == "1" && g.players <= lobby::kUniqueLimit;
    g.running = f["running"] == "1";
    g.password = f["password"] == "1";
    g.phones = f["phones"] == "1" && g.capacity <= lobby::kPhoneLimit;
    return !g.room.empty() && g.room.size() <= 32 && !g.hash.empty() && !g.content.empty() && !g.version.empty();
}

std::string dotted(uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + "." +
           std::to_string((ip >> 8) & 255) + "." + std::to_string(ip & 255);
}
}  // namespace

Listing listing(const lobby::State& room) {
    auto& settings = room.settings;
    auto& rules = settings.rules;
    Listing result;
    result.version = settings.version;
    result.players = unsigned(room.players());
    result.capacity = settings.capacity;
    result.arena = settings.arena;
    result.series = settings.series;
    result.difficulty = settings.difficulty;
    result.mode = match::kEventNames[match::eventNumber(settings.mode, settings.variant)];
    result.rules = rules.overdrive() ? "overdrive" : "xbox";
    result.limits = std::to_string(rules.smacksToWin) + "," + std::to_string(rules.gatesToWin) + "," +
                    std::to_string(rules.flagsAtStart) + ",";
    char frequency[64];
    auto end = std::to_chars(frequency, frequency + sizeof frequency, rules.secondsPerFlag);
    result.limits.append(frequency, end.ptr);
    result.limits += "," + std::to_string(rules.lapsToWin) + "," + std::to_string(rules.flagPointsToWin) + "," + std::to_string(rules.minutes) + "," +
                     std::to_string(rules.teamSmacksToWin);
    result.minutes = unsigned(rules.minutes);
    for (size_t id = 0; id < rules.weaponsOff.words().size() * 32; ++id) {
        if (!rules.weaponsOff.has(id)) continue;
        if (!result.weaponsOff.empty()) result.weaponsOff += ',';
        result.weaponsOff += std::to_string(id);
    }
    if (!room.members.empty()) result.edition = room.members.front().edition;
    result.sameEditionOnly = settings.sameEditionOnly;
    result.content = settings.content;
    result.hash = settings.hash;
    result.computers = rules.computerCars;
    const auto filled = unsigned(match::carsAtLeast(settings.variant));
    if (result.computers && result.players < filled) result.bots = filled - result.players;
    result.unique = room.oneOfEach();
    result.running = room.running;
    result.password = settings.password;
    result.phones = settings.capacity <= lobby::kPhoneLimit;
    return result;
}

Compatibility Listing::compatibility(std::string_view build, std::string_view digest, bool phone) const {
    if (!versionMatches(build)) return Compatibility::Version;
    if (phone && (!phones || capacity > lobby::kPhoneLimit)) return Compatibility::Phone;
    if (digest.empty() || hash != digest) return Compatibility::Content;
    return Compatibility::Ready;
}

Compatibility Listing::compatibility(std::string_view build, std::string_view digest, bool phone,
                                     std::string_view installed, std::string_view source) const {
    const auto exact = compatibility(build, digest, phone);
    if (exact == Compatibility::Phone || exact == Compatibility::Version) return exact;
    if (sameEditionOnly && (edition.empty() || source != edition)) return Compatibility::Edition;
    if (digest.empty()) return Compatibility::Content;
    if (lobby::covers(installed, content))
        return content == "xbox" || content == "ps2" || content == "ps3" ? Compatibility::Ready : exact;
    if (installed == "xbox" && (content == "ps2" || content == "ps3"))
        return sameText(arena, "rh_sp4_arena") ? Compatibility::BossBash : Compatibility::Weapons;
    return Compatibility::Content;
}

bool Filter::matches(const Listing& game) const {
    return (arena.empty() || lobby::sameArena(game.arena, arena)) && (mode.empty() || game.mode == mode) &&
           (rules.empty() || game.rules == rules) && (content.empty() || game.content == content) &&
           (!openOnly || (!game.running && game.players < game.capacity)) && (!hidePrivate || !game.password) &&
           (!phone || (game.phones && game.capacity <= lobby::kPhoneLimit));
}

std::string report(const Listing& game, std::string_view instance, platform::Address local, bool remove) {
    check(instance.size() == 4 && local.unicast());
    auto fields = remove ? Fields{} : columns(game);
    fields["gamename"] = "rerun";
    fields["statechanged"] = remove ? "2" : "3";
    fields["localip0"] = dotted(local.ip);
    fields["localport"] = std::to_string(local.port);
    std::string packet(1, char(3));
    packet += instance;
    for (auto& [name, value] : fields) {
        check(value.size() <= 255);
        for (unsigned char c : value) check(c >= 32 && c <= 126);
        packet += name + char(0) + value + char(0);
    }
    packet.append(remove ? 1 : 7, 0);
    check(packet.size() <= 2048);
    return packet;
}

std::vector<Listing> browse(Socket& master, const std::string& key, const Filter& filter) {
    check(!key.empty());
    auto seed = nonce(8);
    std::string query(9, 0);
    query[3] = 1;
    query[4] = 3;
    query += std::string("rerun") + char(0) + "rerun" + char(0) + seed + char(0);
    for (auto& [name, _] : columns({})) query += "\\" + name;
    query += "\\ws_ping\\ws_region";
    query.append(5, 0);
    query[0] = char(query.size() >> 8);
    query[1] = char(query.size());
    master.write(query);
    Reader r(master);
    r.take(r.byte() ^ 0xec);
    auto salt = r.take(r.byte() ^ 0xea);
    r.decoder.emplace(seed, key, salt);
    r.take(4);
    const auto defaultPort = r.port();
    check(defaultPort != 65535);
    std::vector<std::pair<uint8_t,std::string>> fields;
    for (int i = r.byte(); i; --i) {
        auto type = r.byte();
        check(type <= 2);
        fields.emplace_back(type, r.string());
    }
    std::vector<std::string> dictionary;
    for (int i = r.byte(); i; --i) dictionary.push_back(r.string());

    std::vector<Listing> games;
    for (;;) {
        auto flags = r.byte();
        uint32_t ip = 0;
        for (int i = 0; i < 4; ++i) ip = ip << 8 | r.byte();
        if (ip == 0xffffffff) break;
        Listing entry;
        entry.address = {ip, flags & 16 ? r.port() : defaultPort};
        if (flags & 2) r.take(4);
        if (flags & 32) r.take(2);
        if (flags & 8) r.take(4);
        Fields values;
        auto set = [&](const std::string& name, const std::string& value) {
            check(values.size() < 64 && value.size() <= 255);
            values[name] = value;
        };
        if (flags & 64) for (const auto& [type,name] : fields) {
            if (type) set(name, std::to_string(type == 1 ? r.byte() : r.port()));
            else {
                auto index = r.byte();
                check(index == 255 || index < dictionary.size());
                set(name, index == 255 ? r.string() : dictionary[index]);
            }
        }
        if (flags & 128) for (;;) {
            auto name = r.string();
            if (name.empty()) break;
            set(name, r.string());
        }

        if (entry.address.unicast() && parse(values, entry) && filter.matches(entry)) games.push_back(std::move(entry));
        check(games.size() <= 4096);
    }
    return games;
}

}  // namespace rerun::online::spy
