#pragma once

#include <string>
#include <string_view>

namespace rerun::platform {
// Scoped to the pinned server. An empty value removes this device's login.
std::string deviceLogin(const std::string& server);
bool keepDeviceLogin(const std::string& server, std::string_view value);
}
