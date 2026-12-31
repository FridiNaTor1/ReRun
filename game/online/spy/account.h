#pragma once

#include <string>
#include <vector>

#include "platform/datagram.h"

namespace rerun::online::spy {

// The account channel refuses an empty or different pin.
struct Server {
    uint32_t ip;
    std::string pin, titleKey, version, platform;
    uint16_t master = 27900, nat = 27901, account = 29901, chat = 6667, list = 28910;
    std::string host;  // looked up for `ip` before the first connection, when there is one
};

struct Account {
    uint8_t status = 1;
    std::string id, name, ticket, device, newest, minimum;
};

enum class Operation : uint8_t { Create = 1, SignIn = 2, Remember = 8, Forget = 9 };
// SignIn with an empty name and a device key in place of the password resumes a session.
Account account(const Server& server, Operation operation, std::string_view name, std::string_view credential);
std::string ask(const Server& server, uint8_t operation, const std::vector<std::string_view>& fields);  // the whole answer
std::pair<uint8_t, std::vector<std::string>> request(const Server& server, uint8_t operation,
                                                      const std::vector<std::string_view>& fields);
std::string hex(std::string_view data);

}  // namespace rerun::online::spy
