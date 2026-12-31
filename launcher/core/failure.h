#pragma once
// Something that did not work, as the player gets to read it: `key` is a line of launcher/lang, `detail` a name or number for it.
#include <stdexcept>
#include <string>

namespace rerun::launcher {

struct Failure : std::runtime_error {
    Failure(std::string k, std::string d = {}) : std::runtime_error(d.empty() ? k : k + " [" + d + "]"), key(std::move(k)), detail(std::move(d)) {}
    std::string key, detail;
};

}  // namespace rerun::launcher
