#pragma once
// A party: friends who wait together before, between and after matches. It is one more room of the chat, beside the lobby's, and its
// oldest member leads. This is only what is said and decided. Sockets, lobbies and pages belong to the directory.
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "online/spy/chat.h"

namespace rerun::online::spy {

constexpr std::string_view kPartyRooms = "#GSP!rerun!party_";
constexpr size_t kPartyPlaces = 16;  // the server's limit

struct Friend {
    int64_t id = 0;
    std::string name;
    uint8_t avatar = 1;
    enum class Bond : uint8_t { Friend, Asked, Asks } bond = Bond::Friend;  // Asked: by us
    enum class Doing : uint8_t { Offline, Online, Lobby, Match, Party } doing = Doing::Offline;
    bool invited = false, declined = false;  // by us, and what the answer was
    bool invites = false;                    // us
    bool operator==(const Friend&) const = default;
};

struct Mate {
    // Here: comes along. Busy: in a match. Stays: left the lobby on its own. Cannot: was not let in
    enum class Stand : uint8_t { Here, Busy, Stays, Cannot };
    std::string name;
    bool known = false;  // it has said the rest
    uint8_t avatar = 1;
    std::string version, content, edition, hash;
    bool phone = false;
    Stand stand = Stand::Here;
    bool operator==(const Mate&) const = default;
};

// What the pages show
struct Company {
    bool account = false;           // guests have neither friends nor parties
    bool parties = false;           // the server knows them
    std::string self;
    std::vector<Friend> friends;
    std::vector<Mate> mates;        // the leader first; empty without a party
    bool together = false;          // the leader is in a lobby, and we are not
    std::string note;               // a text's key
    std::string about;              // whom it is about
    uint32_t notes = 0;             // counts them
    bool operator==(const Company&) const = default;
    bool leading() const { return !mates.empty() && mates.front().name == self; }
    bool follows() const { return !mates.empty() && !leading(); }
    const Mate* mate(std::string_view name) const {
        for (const auto& m : mates)
            if (m.name == name) return &m;
        return nullptr;
    }
    const Friend* inviting() const {  // the first friend who invites us
        for (const auto& f : friends)
            if (f.invites) return &f;
        return nullptr;
    }
};

// What the player asks for on a page. `id` is a friend's, `name` a mate's or the new friend's
struct Wish {
    enum class Kind : uint8_t { Invite, Uninvite, Join, Decline, Add, Accept, Reject, Block, Unfriend, Leave, Remove, Follow } kind;
    int64_t id = 0;
    std::string name;
};

// The lobby that this machine is in, as the directory knows it. Without a room: none
struct Whereabouts {
    std::string room, password;
    std::vector<std::string> members;  // the host first
    bool settled = false;              // hosting: on the list; else seated by the host
    bool playing = false;              // a match runs, with us
    bool hosting = false;
    unsigned players = 0, capacity = 0;
    std::map<std::string, uint8_t> groups;  // who came together, by account
};

class Party {
public:
    explicit Party(Mate self, bool account);

    // From the chat: everything that is not about the lobby, and what somebody said in the lobby
    void hear(const ChatReply& line, uint64_t now);
    void overhear(const ChatLine& line, uint64_t now);
    void think(const Whereabouts& where, uint64_t now);
    std::vector<std::string> speak(uint64_t now);  // whole lines, paced below the server's limit

    // What the directory has to do
    struct Order {
        enum class Kind : uint8_t { Come, Back } kind;
        std::string room, password;
    };
    std::optional<Order> order();
    std::vector<std::string> held() const;             // the host keeps a place for each of these accounts
    std::map<std::string, uint8_t> groups() const;     // the host's: who came together, numbered from 1

    void wish(const Wish& wish);
    void invite(int64_t id);
    void uninvite(int64_t id);
    void answer(int64_t id, bool join);     // an invitation
    void add(const std::string& name);
    void bond(const char* command, int64_t id);  // ACCEPT, REJECT, BLOCK, REMOVE
    void leave();
    void remove(const std::string& name);   // the leader's
    void follow();                          // after staying behind
    // What happened to this machine
    void stayed();                          // left the lobby on its own
    void refused();                         // the lobby did not let us in
    void away(bool playing);                // a match without others
    void installed(const Mate& self);       // when the content is known, or another picture was chosen

    const std::string& room() const { return room_; }
    // On a new connection: the party that the old one was in, and who else. A server that has started again knows nothing of it, so
    // the first one back opens it anew and invites the others, who accept by themselves
    void restore(const std::string& room, std::vector<std::string> names, uint64_t now);
    std::vector<std::string> names() const;  // for it: the leader first
    const Company& company() const { return company_; }

private:
    struct Hold {
        std::vector<std::string> names;
        uint64_t until = 0;
        bool came = false;
    };
    struct Memory {
        std::vector<std::string> names;        // who has not been seen again
        uint64_t until = 0, join = 0;          // 0: there is nothing to restore; the JOIN is on its way
        bool refused = false;                  // somebody else has opened it: an invitation will come
        std::map<std::string, uint64_t> asks;  // when to invite each of them
        std::vector<std::string> answered;
    };
    struct Asker {
        uint64_t next = 0;  // no answer before
        std::vector<std::string> brings;
    };

    void enter(const std::string& room, const std::string& token);
    void close(const char* note);
    void regather(uint64_t now);
    void said(const std::string& from, const std::string& text, uint64_t now);
    void lead(uint64_t now);
    void hosted(uint64_t now);
    void call(const std::vector<std::string>& names, const std::string& password, uint64_t now);
    void tell(const std::string& room, const std::string& text);
    void command(std::string line);
    void note(const char* key, std::string about = {});
    Mate::Stand stand() const;
    Mate* mate(std::string_view name);
    bool leading() const { return company_.leading() && joined_; }
    bool with(const std::string& name) const;  // is in our lobby
    bool keep(const std::string& who, std::vector<std::string> names, uint64_t now);
    size_t reserved(const std::string& but) const;
    std::vector<std::string> missing(uint64_t now) const;
    uint8_t groupOf(const std::string& name);

    Mate self_;
    Company company_;
    Whereabouts where_;
    std::string room_;
    bool joined_ = false;
    bool announce_ = false;
    std::vector<Friend> list_;                 // while it comes in
    std::vector<int64_t> waiting_;             // to be invited once the party is open
    std::deque<std::string> lines_, commands_;
    double budget_ = 8;
    uint64_t spoke_ = 0;
    bool asked_ = false;                       // a friends' command is on its way
    uint64_t askAgain_ = 0;
    std::optional<Order> order_;
    Memory memory_;

    // Following
    std::optional<Mate::Stand> out_;           // of the lobby outRoom_
    std::string outRoom_, led_, ledBy_, presented_;
    bool away_ = false, backLater_ = false;

    // Leading
    std::string called_;                       // the lobby that the others were called into
    std::string leaderRoom_;                   // for those who stayed behind: the leader's
    bool fresh_ = false;                       // just entered as the leader: without places for all it goes back
    bool asking_ = false;
    uint64_t answerBy_ = 0, retry_ = 0;
    struct Tries {
        int count = 0;
        uint64_t next = 0;
    };
    std::map<std::string, Tries> tries_;

    // Hosting
    std::map<std::string, Hold> holds_;        // by who asked
    std::map<std::string, Asker> askers_;
    std::map<std::string, uint8_t> groups_;
};

}  // namespace rerun::online::spy
