#pragma once

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "online/spy/account.h"

namespace rerun::online::spy {

// Only known reasons reach the menu. Never display a server's raw reply.
struct Refused : std::runtime_error {
    enum Reason { InUse, Version, Full, Password, Changed, Removed, Timeout };
    Reason reason;
    Refused(Reason why, const char* message) : std::runtime_error(message), reason(why) {}
};

struct ChatLine {
    std::string from, text;
};

// A line of the server as it came
struct ChatReply {
    std::string from, command;
    std::vector<std::string> args;
};

// One lobby's room. Whatever is about another room or about friends goes to replies().
class Chat {
public:
    Chat(const Server& server, const Account& login);
    ~Chat();
    void join(const std::string& room, const std::string& password, bool host);
    void leave();
    void say(const std::string& text);
    void kick(const std::string& name);
    std::vector<ChatLine> poll();
    std::vector<ChatReply> replies();  // since the last call
    void send(const std::string& line);  // answers come later, through replies()
    const std::vector<std::string>& members() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace rerun::online::spy
