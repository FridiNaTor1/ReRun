#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>

#include "online/spy/account.h"

namespace rerun::online::spy {

// Which WarriorSpy server Online uses
struct Config {
    Server server{0x7f000001};
    bool relay = false;
    std::string guests;  // the prefix of guests' names; empty: the server takes none
    std::chrono::milliseconds news = std::chrono::seconds(60);  // between two questions for them
    std::chrono::milliseconds reading{};  // tests: a machine that needs so much longer to read all arenas
};

Config readConfig(const std::filesystem::path& file);  // --warriorspy FILE; throws when it isn't in order
Config publicConfig();  // what players get

// How the program was started. Without a window there is never the public server, whatever else is said.
struct Start {
    bool hidden = false;
    bool folder = false;  // --data
    bool online = false;  // --online: from the launcher
    std::filesystem::path file;
};
enum class Choice : uint8_t { None, File, Public };
Choice chooseServer(const Start& start);

// Looks the server's name up if that is still to be done; throws when nobody knows it
void locate(Server& server, const std::atomic<bool>& stop);

}  // namespace rerun::online::spy
