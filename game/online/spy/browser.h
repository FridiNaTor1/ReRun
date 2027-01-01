#pragma once

#include <map>
#include <optional>
#include <vector>

#include "online/lobby/lobby.h"
#include "online/net/udp.h"
#include "platform/tcp.h"

namespace rerun::online::spy {

enum class Compatibility { Ready, Version, Content, Phone, Edition, BossBash, Weapons };

struct Listing {
    platform::Address address;
    std::string host, room, version, arena, mode, rules, limits, weaponsOff, content, hash;
    unsigned minutes = 0;  // the time of a match, the last of `limits`; 0: none
    unsigned players = 1, capacity = lobby::kUsualCapacity, protocol = kProtocol, bots = 0;  // bots: cars of the computer, now
    bool computers = true, unique = true, running = false, password = false, phones = true;

    unsigned series = 0;  // as lobby::Settings::series
    match::Difficulty difficulty = match::Difficulty::ToonPro;
    std::string edition;
    bool sameEditionOnly = false;
    std::optional<unsigned> pingMs;
    std::string region;

    bool versionMatches(std::string_view build) const { return protocol == kProtocol && version == build; }
    bool original() const { return content == "xbox"; }  // * in the browser
    Compatibility compatibility(std::string_view build, std::string_view digest, bool phone) const;
    Compatibility compatibility(std::string_view build, std::string_view digest, bool phone,
                                std::string_view installed, std::string_view source) const;
    bool compatible(std::string_view build, std::string_view digest, bool phone) const {
        return compatibility(build, digest, phone) == Compatibility::Ready;
    }
};

Listing listing(const lobby::State& room);

struct Filter {
    std::string arena, mode, rules, content;
    bool openOnly = false, hidePrivate = false, phone = false;
    bool matches(const Listing& game) const;
};

std::string nonce(size_t count);
std::string qrResponse(std::string challenge, const std::string& key);
std::string report(const Listing& game, std::string_view instance, platform::Address local, bool remove);
std::vector<Listing> browse(platform::Tcp& master, const std::string& key, const Filter& filter);

}  // namespace rerun::online::spy
