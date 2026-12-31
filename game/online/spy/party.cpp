#include "online/spy/party.h"

#include <algorithm>
#include <charconv>
#include <utility>

#include "data/avatars.h"
#include "online/spy/browser.h"

namespace rerun::online::spy {
namespace {

// Words of the clients to one another; the pages never show them. In the party:
constexpr std::string_view kMe = "!rerun-me", kGo = "!rerun-go", kStay = "!rerun-stay";
// and in the lobby:
constexpr std::string_view kRoom = "!rerun-room", kYes = "!rerun-room-ok", kNo = "!rerun-room-no", kWith = "!rerun-with";

constexpr std::string_view kLobbies = "#GSP!rerun!";  // before a lobby's name

constexpr uint64_t kAnswer = 5000;     // the leader waits so long for the host
constexpr uint64_t kKept = 30000;      // the host keeps places so long
constexpr uint64_t kUnused = 60000;    // and none for a while for who did not use them
constexpr uint64_t kAgain = 20000;     // from one call to the next
constexpr int kCalls = 3;              // of somebody who does not come
constexpr uint64_t kRemember = 120000; // who was together before the connection broke
constexpr uint64_t kLeaderFirst = 4000, kInTurn = 3000;  // the leader opens the party again, and one after the other invites
constexpr double kLines = 4, kBurst = 8;  // a second and at once; the lobby needs the rest of the server's twenty

// The original service's states of a friend
constexpr uint32_t kOnline = 0x1, kSent = 0x04000000, kInvites = 0x08000000, kAccepted = 0x10000000, kDeclined = 0x20000000,
                   kAsked = 0x40000000, kAsks = 0x80000000;

template <class T>
bool number(std::string_view text, T& out) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc{} && end == text.data() + text.size();
}

std::vector<std::string_view> words(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty() && out.size() < 64) {
        const size_t end = std::min(text.find(' '), text.size());
        if (end) out.push_back(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

bool plain(std::string_view text, size_t longest) {
    return !text.empty() && text.size() <= longest && std::all_of(text.begin(), text.end(), [](char c) { return c > ' ' && c <= '~'; });
}

bool lobbyName(std::string_view text) {
    constexpr std::string_view letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
    return !text.empty() && text.size() <= 32 && !text.starts_with("party_") && text.find_first_not_of(letters) == text.npos;
}

template <class List, class T>
bool has(const List& list, const T& one) { return std::find(list.begin(), list.end(), one) != list.end(); }

// A value that is not known yet has to stay a word
std::string word(const std::string& text) { return text.empty() ? "-" : text; }
std::string value(std::string_view word) { return word == "-" ? std::string() : std::string(word); }

std::string roomName() { return std::string(kPartyRooms) + hex(nonce(10)); }

std::string joined(std::string_view first, const std::vector<std::string>& names) {
    std::string out(first);
    for (const auto& name : names) out += " " + name;
    return out;
}

}  // namespace

Party::Party(Mate self, bool account) : self_(std::move(self)) {
    self_.known = true;
    company_.account = account;
    company_.self = self_.name;
}

Mate* Party::mate(std::string_view name) { return const_cast<Mate*>(company_.mate(name)); }

void Party::note(const char* key, std::string about) {
    company_.note = key;
    company_.about = std::move(about);
    ++company_.notes;
}

void Party::tell(const std::string& room, const std::string& text) {
    if (!room.empty() && lines_.size() < 256) lines_.push_back("PRIVMSG " + room + " :" + text);
}

void Party::command(std::string line) {
    if (company_.account && commands_.size() < 64) commands_.push_back(std::move(line));
}

std::vector<std::string> Party::speak(uint64_t now) {
    std::vector<std::string> out;
    budget_ = std::min(kBurst, budget_ + static_cast<double>(now - std::exchange(spoke_, now)) * kLines / 1000);
    if (now >= askAgain_) {
        if (asked_ && !commands_.empty()) commands_.pop_front();  // no answer came
        asked_ = false;
        if (!commands_.empty() && budget_ >= 1) {
            out.push_back(commands_.front());
            asked_ = true, askAgain_ = now + kAnswer;
            --budget_;
        }
    }
    if (announce_ && joined_ && budget_ >= 1) {
        announce_ = false;
        --budget_;
        const auto& s = self_;
        out.push_back("PRIVMSG " + room_ + " :" + std::string(kMe) + " " + std::to_string(s.avatar) + " " + word(s.version) + " " + word(s.content) + " " +
                      word(s.edition) + " " + word(s.hash) + (s.phone ? " 1 " : " 0 ") + std::to_string(static_cast<int>(s.stand)));
    }
    while (!lines_.empty() && budget_ >= 1) {
        out.push_back(std::move(lines_.front()));
        lines_.pop_front();
        --budget_;
    }
    return out;
}

std::optional<Party::Order> Party::order() { return std::exchange(order_, std::nullopt); }

// ---- The room

void Party::enter(const std::string& room, const std::string& token) {
    if (!room_.empty() && room_ != room) leave();
    room_ = room;
    joined_ = false;
    lines_.push_back("JOIN " + room + (token.empty() ? "" : " " + token));
}

void Party::close(const char* key) {
    if (key) note(key);
    room_.clear();
    joined_ = announce_ = false;
    company_.mates.clear();
    waiting_.clear();
    called_.clear(), leaderRoom_.clear(), led_.clear(), ledBy_.clear();
    out_.reset(), outRoom_.clear();
    fresh_ = asking_ = backLater_ = false;
    tries_.clear();
    order_.reset();
    company_.together = false;
    memory_ = {};
}

void Party::leave() {
    if (room_.empty()) return;
    lines_.push_back("PART " + room_);
    close(nullptr);
}

void Party::restore(const std::string& room, std::vector<std::string> names, uint64_t now) {
    spoke_ = now;
    if (room.empty()) return;
    room_ = room;
    const bool first = names.empty() || names.front() == self_.name;
    memory_ = {std::move(names), now + kRemember, now + (first ? 0 : kLeaderFirst), false, {}, {}};
}

std::vector<std::string> Party::names() const {
    if (!joined_) return memory_.names;
    std::vector<std::string> out;
    for (const auto& m : company_.mates) out.push_back(m.name);
    return out;
}

void Party::regather(uint64_t now) {
    auto& m = memory_;
    if (!m.until) return;
    if (m.join && now >= m.join && company_.parties) {
        m.join = 0;
        lines_.push_back("JOIN " + room_);
    }
    if (joined_) std::erase_if(m.names, [&](const auto& name) { return mate(name) != nullptr; });
    if (joined_ && (m.names.empty() || now >= m.until)) return void(m = {});
    if (now >= m.until) return close("party_over");
    size_t turn = 0;
    while (turn < company_.mates.size() && company_.mates[turn].name != self_.name) ++turn;
    for (const auto& f : company_.friends) {
        if (f.bond != Friend::Bond::Friend || !has(m.names, f.name)) continue;
        if (!joined_) {
            if (!m.refused || !f.invites || has(m.answered, f.name)) continue;
            m.answered.push_back(f.name);
            return answer(f.id, true);
        }
        if (f.doing == Friend::Doing::Offline || f.invited) continue;
        uint64_t& due = m.asks[f.name];
        if (!due) due = now + 1000 + turn * kInTurn;
        if (now < due) continue;
        due = now + kAgain;
        invite(f.id);
    }
}

void Party::wish(const Wish& w) {
    using Kind = Wish::Kind;
    switch (w.kind) {
    case Kind::Invite: return invite(w.id);
    case Kind::Uninvite: return uninvite(w.id);
    case Kind::Join: return answer(w.id, true);
    case Kind::Decline: return answer(w.id, false);
    case Kind::Add: return add(w.name);
    case Kind::Accept: return bond("ACCEPT", w.id);
    case Kind::Reject: return bond("REJECT", w.id);
    case Kind::Block: return bond("BLOCK", w.id);
    case Kind::Unfriend: return bond("REMOVE", w.id);
    case Kind::Leave: return leave();
    case Kind::Remove: return remove(w.name);
    case Kind::Follow: return follow();
    }
}

void Party::invite(int64_t id) {
    if (!company_.account || !company_.parties) return;
    if (memory_.refused && !joined_) close(nullptr);  // the player does not wait for the old one
    if (room_.empty()) enter(roomName(), {});
    if (joined_) command("INVITE " + std::to_string(id) + " " + room_);
    else if (!has(waiting_, id) && waiting_.size() < kPartyPlaces) waiting_.push_back(id);
}

void Party::uninvite(int64_t id) { command("UNINVITE " + std::to_string(id)); }
void Party::answer(int64_t id, bool join) { command("ANSWER " + std::to_string(id) + (join ? " 1" : " 0")); }
void Party::bond(const char* what, int64_t id) { command("FRIEND " + std::string(what) + " " + std::to_string(id)); }

void Party::add(const std::string& name) {
    if (!plain(name, 30)) return note("party_nobody", name);
    command("FRIEND ADD " + name);
}

void Party::remove(const std::string& name) {
    if (leading() && name != self_.name && mate(name)) lines_.push_back("KICK " + room_ + " " + name);
}

void Party::installed(const Mate& self) {
    Mate now = self;
    now.known = true, now.stand = self_.stand;
    if (self_ == now) return;
    self_ = std::move(now);
    announce_ = joined_;
    if (Mate* me = mate(self_.name)) *me = self_;
}

// ---- What the chat says

void Party::hear(const ChatReply& line, uint64_t now) {
    const auto& args = line.args;
    if (line.command == "005") {
        company_.parties |= company_.account && std::any_of(args.begin(), args.end(), [](const auto& what) { return what.starts_with("PARTY="); });
        return;
    }
    if (line.command == "820" && args.size() >= 6) {
        Friend f;
        uint32_t flags = 0;
        int doing = 0, avatar = 0;
        if (list_.size() >= 256 || !number(args[1], f.id) || !plain(args[2], 64) || !number(args[3], flags) || !number(args[4], doing)) return;
        f.name = args[2];
        if (args.size() >= 7) number(args[6], avatar);
        f.avatar = avatars::valid(avatar);
        f.bond = flags & kAsks ? Friend::Bond::Asks : flags & kAsked ? Friend::Bond::Asked : Friend::Bond::Friend;
        using Doing = Friend::Doing;
        f.doing = !(flags & kOnline) ? Doing::Offline : doing == 4 ? Doing::Party : doing == 3 ? Doing::Match : doing == 2 ? Doing::Lobby : Doing::Online;
        f.invited = (flags & kSent) && !(flags & (kAccepted | kDeclined));
        f.declined = flags & kDeclined;
        f.invites = flags & kInvites;
        list_.push_back(std::move(f));
        return;
    }
    if (line.command == "821") {
        // Who wants something from us first, then who is there
        const auto rank = [](const Friend& f) {
            return f.invites ? 0 : f.bond == Friend::Bond::Asks ? 1 : f.bond == Friend::Bond::Asked ? 4 : f.doing == Friend::Doing::Offline ? 3 : 2;
        };
        std::stable_sort(list_.begin(), list_.end(), [&](const Friend& a, const Friend& b) { return rank(a) < rank(b); });
        company_.friends = std::exchange(list_, {});
        // Two of the party may have invited us
        for (auto& f : company_.friends)
            if (f.invites && joined_ && mate(f.name)) {
                f.invites = false;
                if (!has(commands_, "ANSWER " + std::to_string(f.id) + " 0")) answer(f.id, false);
            }
        return;
    }
    if (line.command == "822" && args.size() >= 3) {
        int status = 0;
        if (!asked_ || commands_.empty() || !number(args[2], status)) return;
        asked_ = false;
        if (status == 4) return void(askAgain_ = now + 1200);  // too fast: the same once more
        askAgain_ = now;
        const std::string done = std::exchange(commands_.front(), {});
        commands_.pop_front();
        if (done.starts_with("FRIEND ADD "))
            return note(status == 0 ? "party_asked" : status == 3 ? "party_many" : "party_nobody", done.substr(11));
        if (status == 0) return;
        if (done.starts_with("ANSWER")) {
            if (done.ends_with(" 1") && !memory_.until) note("party_over");
        } else if (done.starts_with("INVITE")) {
            for (const auto& f : company_.friends)
                if (memory_.asks.contains(f.name) && done.starts_with("INVITE " + std::to_string(f.id) + " ")) return;
            note(status == 3 ? "party_full" : "party_no");
        }
        return;
    }
    if (line.command == "823" && args.size() >= 5) {
        if (args[4].starts_with(kPartyRooms) && args[3].starts_with('~') && args[3].size() > 1 && plain(args[3], 64) && plain(args[4], 64) && (args[4] != room_ || !joined_)) enter(args[4], args[3]);
        return;
    }
    if (room_.empty()) return;
    const bool here = !args.empty() && args[0] == room_;
    auto& mates = company_.mates;
    if (line.command == "353" && args.size() >= 4 && args[2] == room_) {
        const auto before = std::exchange(mates, {});
        for (auto name : words(args.back())) {
            if (name.starts_with('@')) name.remove_prefix(1);
            const auto old = std::find_if(before.begin(), before.end(), [&](const Mate& m) { return m.name == name; });
            if (name == self_.name) mates.push_back(self_);
            else if (old != before.end()) mates.push_back(*old);
            else mates.push_back({.name = std::string(name)});
        }
    } else if (line.command == "366" && args.size() >= 2 && args[1] == room_) {
        joined_ = announce_ = true;
        // Let in without an invitation, and others are there: the server has not forgotten the party, and who is missing has left it
        if (!memory_.refused && mates.size() > 1) memory_ = {};
        for (const int64_t id : std::exchange(waiting_, {})) invite(id);
    } else if ((line.command == "471" || line.command == "475") && args.size() >= 2 && args[1] == room_) {
        if (memory_.until && line.command == "475") return void(memory_.refused = true);
        close(line.command == "471" ? "party_full" : "party_over");
    } else if (line.command == "JOIN" && here) {
        if (line.from != self_.name && !mate(line.from)) mates.push_back({.name = line.from});
        tries_.erase(line.from);
        announce_ = true;
    } else if ((line.command == "PART" && here) || (line.command == "KICK" && here && args.size() >= 2)) {
        const std::string who = line.command == "KICK" ? args[1] : line.from;
        if (who == self_.name) {
            if (line.command == "KICK") close("party_removed");
            return;
        }
        const bool first = !mates.empty() && mates.front().name == who;
        std::erase_if(mates, [&](const Mate& m) { return m.name == who; });
        if (!first) return;
        // Whoever leads now keeps the lobby that it is in, and nobody is taken out of one
        backLater_ = false;
        leaderRoom_.clear();
        if (leading()) called_ = where_.room, fresh_ = asking_ = false, retry_ = now + 1000;
    } else if (line.command == "PRIVMSG" && here && args.size() >= 2) {
        said(line.from, args[1], now);
    }
}

void Party::said(const std::string& from, const std::string& text, uint64_t) {
    Mate* who = mate(from);
    const auto part = words(text);
    if (!who || part.empty() || from == self_.name) return;
    if (part[0] == kMe && part.size() >= 8) {
        int avatar = 0, phone = 0, stand = 0;
        if (!number(part[6], phone) || !number(part[7], stand) || stand < 0 || stand > 3) return;
        for (size_t i = 2; i < 6; ++i)
            if (part[i].size() > 64) return;
        number(part[1], avatar);
        const Mate was = *who;
        *who = {from, true, avatars::valid(avatar), value(part[2]), value(part[3]), value(part[4]), value(part[5]),
                phone != 0, static_cast<Mate::Stand>(stand)};
        if (was.stand == who->stand) return;
        tries_.erase(from);
        if (was.known && who->stand == Mate::Stand::Cannot) note("party_cannot_come", from);
        return;
    }
    // Only the leader's word counts, and only while it leads: the server writes the names and keeps the order
    if (company_.mates.front().name != from) return;
    if (part[0] == kGo && part.size() >= 2 && lobbyName(part[1]) && (part.size() < 3 || part[2].size() <= 32)) {
        leaderRoom_ = part[1];
        backLater_ = false;
        if (out_ && outRoom_ == leaderRoom_) return;
        out_.reset();
        if (where_.room == leaderRoom_) return void((led_ = leaderRoom_, ledBy_ = from));
        if (away_ || where_.playing) return;
        led_ = leaderRoom_, ledBy_ = from;
        order_ = {Order::Kind::Come, led_, part.size() > 2 ? std::string(part[2]) : std::string()};
    } else if (part[0] == kStay) {
        leaderRoom_.clear();
        out_.reset();
        if (order_ && order_->kind == Order::Kind::Come) order_.reset();
        if (led_.empty() || where_.room != led_) return;
        if (where_.playing) backLater_ = true;
        else order_ = {Order::Kind::Back, {}, {}};
    }
}

// ---- The lobby

bool Party::with(const std::string& name) const { return has(where_.members, name); }

Mate::Stand Party::stand() const { return away_ || where_.playing ? Mate::Stand::Busy : out_.value_or(Mate::Stand::Here); }

// Who should be in the leader's lobby and is not
std::vector<std::string> Party::missing(uint64_t now) const {
    std::vector<std::string> out;
    for (const auto& m : company_.mates) {
        if (m.name == self_.name || !m.known || m.stand != Mate::Stand::Here || with(m.name)) continue;
        if (const auto tries = tries_.find(m.name); tries != tries_.end() && (tries->second.count >= kCalls || now < tries->second.next)) continue;
        out.push_back(m.name);
    }
    return out;
}

void Party::call(const std::vector<std::string>& names, const std::string& password, uint64_t now) {
    for (const auto& name : names) tries_[name] = {tries_[name].count + 1, now + kAgain};
    called_ = where_.room;
    tell(room_, std::string(kGo) + " " + called_ + (password.empty() ? "" : " " + password));
}

void Party::lead(uint64_t now) {
    if (!leading()) return;
    if (!called_.empty() && called_ != where_.room) {
        tell(room_, std::string(kStay));
        called_.clear();
    }
    if (where_.room.empty() || !where_.settled) return;
    if (asking_) {
        if (now < answerBy_) return;
        asking_ = false;  // no answer is a no
        retry_ = now + kAgain;
        note("party_places");
        if (std::exchange(fresh_, false)) order_ = {Order::Kind::Back, {}, {}};
        return;
    }
    const auto names = missing(now);
    if (names.empty()) {
        // Once everybody has said who it is, there is no way back: later ones are called into the same lobby
        if (std::all_of(company_.mates.begin(), company_.mates.end(), [](const Mate& m) { return m.known; })) fresh_ = false;
        return;
    }
    if (now < retry_) return;
    if (!where_.hosting) {
        tell(std::string(kLobbies) + where_.room, joined(kRoom, names));
        asking_ = true, answerBy_ = now + kAnswer;
        return;
    }
    fresh_ = false;
    if (!keep(self_.name, names, now)) {
        retry_ = now + kAgain;
        return note("party_places");
    }
    call(names, where_.password, now);
}

size_t Party::reserved(const std::string& but) const {
    size_t out = 0;
    for (const auto& [who, hold] : holds_)
        if (who != but) out += static_cast<size_t>(std::count_if(hold.names.begin(), hold.names.end(), [&](const auto& name) { return !with(name); }));
    return out;
}

// Places for these and for those that the same player brings already
bool Party::keep(const std::string& who, std::vector<std::string> names, uint64_t now) {
    const auto old = holds_.find(who);
    if (old != holds_.end())
        for (const auto& name : old->second.names)
            if (!has(names, name)) names.push_back(name);
    std::erase_if(names, [&](const auto& name) { return with(name); });
    if (where_.players + reserved(who) + names.size() > where_.capacity) return false;
    // Asking again keeps places no longer for those who do not come
    const uint64_t until = old == holds_.end() || old->second.came || who == self_.name ? now + kKept : old->second.until;
    holds_[who] = {std::move(names), until, false};
    return true;
}

std::vector<std::string> Party::held() const {
    std::vector<std::string> out;
    for (const auto& [_, hold] : holds_)
        for (const auto& name : hold.names)
            if (!with(name) && !has(out, name)) out.push_back(name);
    return out;
}

uint8_t Party::groupOf(const std::string& name) {
    if (const auto it = groups_.find(name); it != groups_.end()) return it->second;
    for (uint8_t id = 1; id != 0; ++id)
        if (std::none_of(groups_.begin(), groups_.end(), [&](const auto& g) { return g.second == id; })) return id;
    return 0;
}

std::map<std::string, uint8_t> Party::groups() const { return groups_; }

void Party::hosted(uint64_t now) {
    if (!where_.hosting) {
        holds_.clear(), askers_.clear(), groups_.clear();
        return;
    }
    // What the host before us had decided stays, and whoever has left gives its number back
    for (const auto& [name, id] : where_.groups)
        if (id && with(name)) groups_.try_emplace(name, id);
    std::erase_if(groups_, [&](const auto& g) { return !with(g.first); });
    std::erase_if(askers_, [&](const auto& a) { return !with(a.first) && now >= a.second.next; });
    for (auto it = holds_.begin(); it != holds_.end();) {
        auto& hold = it->second;
        for (const auto& name : hold.names) hold.came |= with(name);
        if (now < hold.until) {
            ++it;
            continue;
        }
        if (!hold.came && it->first != self_.name) askers_[it->first].next = now + kUnused;
        it = holds_.erase(it);
    }
    // Our own party needs nobody's word in the lobby: the server says who is in it
    if (joined_)
        for (const auto& m : company_.mates)
            if (m.name != self_.name && with(m.name)) {
                const uint8_t id = groupOf(self_.name);
                groups_[self_.name] = groups_[m.name] = id;
            }
}

void Party::overhear(const ChatLine& line, uint64_t now) {
    const auto part = words(line.text);
    if (part.empty() || !with(line.from) || line.from == self_.name) return;
    const bool host = where_.members.front() == line.from;
    if (host && part.size() >= 2 && part[1] == self_.name && (part[0] == kYes || part[0] == kNo)) {
        if (!asking_ || !leading()) return;
        asking_ = false;
        retry_ = now + (part[0] == kNo ? kAgain : kAnswer);
        const bool first = std::exchange(fresh_, false);
        if (part[0] == kNo) {
            note("party_places");
            if (first) order_ = {Order::Kind::Back, {}, {}};
            return;
        }
        return call(missing(now), part.size() > 2 && part[2].size() <= 32 ? std::string(part[2]) : where_.password, now);
    }
    if (!where_.hosting) return;
    if (part[0] == kRoom && part.size() >= 2 && part.size() <= kPartyPlaces) {
        Asker& asker = askers_[line.from];
        if (now < asker.next) return;
        asker.next = now + kAnswer;
        std::vector<std::string> names;
        for (size_t i = 1; i < part.size(); ++i) {
            if (!plain(part[i], 64)) return;
            names.emplace_back(part[i]);
        }
        const bool fits = keep(line.from, names, now);
        if (fits)
            for (auto& name : names)
                if (!has(asker.brings, name) && asker.brings.size() < 64) asker.brings.push_back(std::move(name));
        const std::string password = fits && !where_.password.empty() ? " " + where_.password : "";
        tell(std::string(kLobbies) + where_.room, std::string(fits ? kYes : kNo) + " " + line.from + password);
    } else if (part[0] == kWith && part.size() == 2) {
        // Both have to say it: the one that brings and the one that comes
        const std::string leader(part[1]);
        const auto it = askers_.find(leader);
        if (it == askers_.end() || !with(leader) || !has(it->second.brings, line.from)) return;
        const uint8_t id = groupOf(leader);
        groups_[leader] = groups_[line.from] = id;
    }
}

void Party::think(const Whereabouts& where, uint64_t now) {
    const std::string before = std::exchange(where_, where).room;
    if (before != where_.room) {
        fresh_ = !where_.room.empty() && leading() && called_ != where_.room;
        asking_ = false, retry_ = now;
        tries_.clear();
        presented_.clear();
        holds_.clear(), askers_.clear(), groups_.clear();
    }
    if (self_.stand != stand()) {
        self_.stand = stand();
        if (Mate* me = mate(self_.name)) me->stand = self_.stand;
        announce_ = joined_;
    }
    if (backLater_ && !where_.playing) {
        backLater_ = false;
        if (!led_.empty() && where_.room == led_) order_ = {Order::Kind::Back, {}, {}};
    }
    if (company_.follows() && where_.settled && !where_.room.empty() && where_.room == led_ && presented_ != led_) {
        presented_ = led_;
        tell(std::string(kLobbies) + where_.room, std::string(kWith) + " " + ledBy_);
    }
    regather(now);
    hosted(now);
    lead(now);
    company_.together = company_.follows() && !leaderRoom_.empty() && where_.room != leaderRoom_ && out_.has_value();
}

void Party::follow() {
    if (!out_) return;
    out_.reset();
    outRoom_.clear();
    announce_ = joined_;
}

void Party::stayed() {
    if (company_.follows() && !where_.room.empty() && where_.room == leaderRoom_) out_ = Mate::Stand::Stays, outRoom_ = where_.room;
}

void Party::refused() {
    if (company_.follows()) out_ = Mate::Stand::Cannot, outRoom_ = led_;
}

void Party::away(bool playing) { away_ = playing; }

}  // namespace rerun::online::spy
