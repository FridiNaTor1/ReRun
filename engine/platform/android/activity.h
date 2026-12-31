#pragma once

#include <optional>
#include <string>

namespace rerun::activity {
void play(const std::string& folder, const std::string& later);
bool playing();
void chooseDisc(bool folder);
std::optional<std::string> disc();
void share(const std::string& report);   // through the system's share menu
bool open(const std::string& address);  // in the browser
// The page behind an address, through the system's own client (its certificates and proxy). `why`: empty, or one of launcher/core/http.h's words
std::string get(const std::string& url, bool api, bool secure, const std::string& agent, size_t most, std::string& why);
}  // namespace rerun::activity
