#include "online/spy/config.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

#include "platform/tcp.h"

namespace rerun::online::spy {
namespace {
constexpr const char* kPlatform =
#if defined(__ANDROID__)
    "Android";
#elif defined(_WIN32)
    "Windows";
#elif defined(__APPLE__)
    "macOS";
#else
    "Linux";
#endif

uint32_t readIp(std::string_view text) {
    const char* p = text.data();
    const char* end = p + text.size();
    uint32_t ip = 0;
    for (int i = 0; i < 4; ++i) {
        unsigned octet;
        auto [next, ec] = std::from_chars(p, end, octet);
        if (ec != std::errc{} || octet > 255 || (i == 3 ? next != end : next == end || *next != '.'))
            throw std::runtime_error("Invalid WarriorSpy IPv4 address");
        ip = ip << 8 | octet;
        p = next + (i != 3);
    }
    if (!platform::Address{ip, 1}.unicast()) throw std::runtime_error("Invalid WarriorSpy address");
    return ip;
}
}  // namespace

Config readConfig(const std::filesystem::path& file) {
    Config out;
    std::ifstream input(file);
    auto& s = out.server;
    std::string route;
    if (!(input >> s.pin >> s.titleKey >> s.master >> s.nat >> s.account >> s.chat >> s.list >> route) ||
        !s.master || !s.nat || !s.account || !s.chat || !s.list || s.pin.size() != 64 ||
        s.pin.find_first_not_of("0123456789abcdef") != s.pin.npos || s.titleKey.size() > 32 ||
        (route != "auto" && route != "relay")) throw std::runtime_error("Invalid private WarriorSpy settings");
    out.relay = route == "relay";
    for (std::string option; input >> option;) {
        if (option.starts_with("guests=")) out.guests = option.substr(7);
        else if (option.starts_with("server=")) s.ip = readIp(std::string_view(option).substr(7));
        else if (option.starts_with("news=")) out.news = std::chrono::milliseconds(std::max(100ul, std::strtoul(option.c_str() + 5, nullptr, 10)));
        else if (option.starts_with("reading=")) out.reading = std::chrono::milliseconds(std::strtoul(option.c_str() + 8, nullptr, 10));
        else throw std::runtime_error("Invalid WarriorSpy setting");
    }
    if (out.guests.size() > 20 || out.guests.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != out.guests.npos)
        throw std::runtime_error("Invalid guest prefix");
    s.platform = kPlatform;
    return out;
}

Config publicConfig() {
    Config out;
    out.server.ip = 0;
    out.server.host = "warriorspy.fridinator.fo";
    out.server.pin = "91637235837841213b65b94e76d411032441761c6834c24c208fd2a3dfba8a0e";
    out.server.titleKey = "RERUN1";
    out.server.platform = kPlatform;
    return out;
}

Choice chooseServer(const Start& start) {
    if (!start.file.empty()) return Choice::File;
    return !start.hidden && (start.online || !start.folder) ? Choice::Public : Choice::None;
}

void locate(Server& server, const std::atomic<bool>& stop) {
    if (server.host.empty() || server.ip) return;
    server.ip = platform::resolve(server.host, 10000, stop);
    if (!server.ip) throw std::runtime_error("The server's name is not known");
}

}  // namespace rerun::online::spy
