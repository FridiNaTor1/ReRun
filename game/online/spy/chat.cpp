// Chat streams and line reader from FSWLauncher fsw/network/peer.cpp.
#include "online/spy/chat.h"
#include "platform/tcp.h"

#include <algorithm>
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace rerun::online::spy {
namespace {
using Clock = std::chrono::steady_clock;
using Socket = platform::Tcp;
using namespace std::chrono_literals;

void require(bool ok, const char* why = "Invalid WarriorSpy chat") {
    if (!ok) throw std::runtime_error(why);
}

struct Stream {
    uint8_t box[256]{}, x = 0, y = 0;
    bool active = false;
    void init(std::string challenge, const std::string& key) {
        require(!challenge.empty() && !key.empty());
        for (size_t i = 0; i < challenge.size(); ++i) challenge[i] ^= key[i % key.size()];
        for (int i = 0; i < 256; ++i) box[i] = 255 - i;
        uint8_t j = 0;
        for (int i = 0; i < 256; ++i) {
            j += box[i] + challenge[i % challenge.size()];
            std::swap(box[i], box[j]);
        }
        x = y = 0;
        active = true;
    }
    std::string apply(std::string data) {
        if (active) for (char& c : data) {
            y += box[++x];
            std::swap(box[x], box[y]);
            c ^= box[uint8_t(box[x] + box[y])];
        }
        return data;
    }
};
std::string readUntil(Socket& socket, std::string& buffer, std::string_view delim,
                      Clock::time_point deadline, Stream& stream) {
    for (;;) {
        auto at = buffer.find(delim);
        if (at != buffer.npos) {
            std::string line = buffer.substr(0, at);
            buffer.erase(0, at + delim.size());
            return line;
        }
        require(buffer.size() <= 8192);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        require(ms > 0 && socket.ready(int(ms)), "WarriorSpy timed out");
        buffer += stream.apply(socket.read());
    }
}
struct Line : ChatReply {
    explicit Line(const std::string& text) {
        std::istringstream input(text);
        input >> command;
        if (command.starts_with(':')) {
            from = command.substr(1, command.find('!') - 1);
            input >> command;
        }
        for (std::string part; input >> part;) {
            if (part.starts_with(':')) {
                std::string rest;
                std::getline(input, rest);
                args.push_back(part.substr(1) + rest);
                break;
            }
            args.push_back(part);
        }
    }
};
}


struct Chat::Impl {
    Socket socket;
    Stream rx, tx;
    std::string buffer, room, name;
    std::vector<std::string> members;
    std::vector<ChatLine> messages;
    std::vector<ChatReply> others;
    Clock::time_point last;

    void send(const std::string& text) {
        require(text.size() <= 4094 && text.find_first_of("\r\n\0", 0, 3) == text.npos);
        socket.write(tx.apply(text + "\r\n"));
        last = Clock::now();
    }

    // The room that a line is about, or nothing
    static std::string_view roomOf(const Line& line) {
        const auto& c = line.command;
        const size_t at = c == "353" ? 2 : c == "366" || c == "471" || c == "475" || c == "702" ? 1 : 0;
        const bool rooms = at || c == "JOIN" || c == "PART" || c == "KICK" || c == "PRIVMSG";
        return rooms && line.args.size() > at ? std::string_view(line.args[at]) : std::string_view();
    }

    void dispatch(const Line& line) {
        const auto& args = line.args;
        const auto about = roomOf(line);
        if ((!about.empty() && about != room) || line.command == "005" || (line.command >= "820" && line.command <= "823")) {
            if (others.size() < 1024) others.push_back(line);
            return;
        }
        if (line.command == "433" || line.command == "434") throw Refused(Refused::InUse, "Account already online");
        if (line.command == "465") throw Refused(Refused::Version, "Update required");
        if (line.command == "471") throw Refused(Refused::Full, "Room full");
        if (line.command == "475") throw Refused(Refused::Password, "Incorrect room password");
        if (line.command >= "400" && line.command < "600") throw std::runtime_error("WarriorSpy refused chat request");
        if (room.empty()) return;
        if (line.command == "QUIT") std::erase(members, line.from);
        if (line.command == "353" && args.size() >= 4 && args[2] == room) {
            members.clear();
            std::istringstream names(args.back());
            for (std::string who; names >> who;) members.push_back(who.starts_with('@') ? who.substr(1) : who);
        }
        if (args.empty() || args[0] != room) return;
        if (line.command == "JOIN" && std::find(members.begin(), members.end(), line.from) == members.end())
            members.push_back(line.from);
        if (line.command == "PART") std::erase(members, line.from);
        if (line.command == "KICK" && args.size() >= 2) {
            std::erase(members, args[1]);
            if (args[1] == name) {
                room.clear();
                members.clear();
                throw Refused(Refused::Removed, "Removed from room");
            }
        }
        if (line.command == "PRIVMSG" && args.size() == 2 && messages.size() < 256) messages.push_back({line.from, args[1]});
        require(members.size() <= 256);
    }

    Line wait(std::string_view command) {
        const auto end = Clock::now() + 15s;
        while (Clock::now() < end) {
            Line line(readUntil(socket, buffer, "\r\n", end, rx));
            dispatch(line);
            if (line.command == command && (command != "PART" || line.from == name) && (room.empty() || roomOf(line).empty() || roomOf(line) == room)) return line;
        }
        throw std::runtime_error("Chat timed out");
    }

    Impl(const Server& server, const Account& login) : socket({server.ip, server.chat}), name(login.name) {
        require(!login.status && !name.empty() && (login.ticket.size() == 32 || (login.ticket.empty() && login.id.empty())));
        send("CRYPT des 1 rerun");
        auto args = wait("705").args;
        require(args.size() >= 3);
        tx.init(args[1], server.titleKey);
        rx.init(args[2], server.titleKey);
        if (!login.ticket.empty()) {
            send("LOGIN 1 * " + hex(login.ticket) + " :" + name + "@rerun");
            wait("707");
        } else {
            send("VERSION " + server.version);  // the sign-in says it for everybody else
        }
        send("NICK " + name);
        wait("001");
    }
};

Chat::Chat(const Server& server, const Account& login) : impl(std::make_unique<Impl>(server, login)) {}
Chat::~Chat() = default;

void Chat::join(const std::string& room, const std::string& password, bool host) {
    require(!room.empty() && room.size() <= 32 && room.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == room.npos);
    require(password.size() <= 32 && password.find(' ') == password.npos);
    leave();
    auto& s = *impl;
    s.room = "#GSP!rerun!" + room;
    try {
        s.send("JOIN " + s.room + (password.empty() ? "" : " " + password));
        s.wait("366");
        if (s.members.empty() || (s.members.front() == s.name) != host)
            throw Refused(Refused::Changed, "Room changed");
        if (host && !password.empty()) s.send("MODE " + s.room + " +k " + password);
    } catch (...) {
        if (!s.members.empty()) s.send("PART " + s.room);
        s.members.clear();
        s.room.clear();
        throw;
    }
}

void Chat::leave() {
    auto& s = *impl;
    if (s.room.empty()) return;
    s.send("PART " + s.room);
    s.wait("PART");
    s.room.clear();
    s.members.clear();
    s.messages.clear();
}

void Chat::say(const std::string& text) {
    require(!impl->room.empty() && !text.empty() && text.size() <= 400);
    impl->send("PRIVMSG " + impl->room + " :" + text);
}

void Chat::kick(const std::string& name) {
    require(std::find(impl->members.begin(), impl->members.end(), name) != impl->members.end());
    impl->send("KICK " + impl->room + " " + name);
}

std::vector<ChatLine> Chat::poll() {
    auto& s = *impl;
    if (Clock::now() - s.last > 120s) s.send("PING");
    for (int i = 0; i < 128; ++i) {
        auto end = s.buffer.find("\r\n");
        if (end != s.buffer.npos) {
            s.dispatch(Line(s.buffer.substr(0, end)));
            s.buffer.erase(0, end + 2);
        } else {
            require(s.buffer.size() <= 4096);
            if (!s.socket.ready(0)) break;
            s.buffer += s.rx.apply(s.socket.read());
        }
    }
    return std::exchange(s.messages, {});
}

std::vector<ChatReply> Chat::replies() { return std::exchange(impl->others, {}); }
void Chat::send(const std::string& line) { impl->send(line); }

const std::vector<std::string>& Chat::members() const { return impl->members; }

}  // namespace rerun::online::spy
