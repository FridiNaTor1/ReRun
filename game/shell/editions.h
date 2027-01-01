#pragma once
// The installed versions of the game, for a replay: only the one that a match was played with plays it again the same way. The launcher installs
// each into a folder of its own, all side by side (launcher/core/install.h).
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "data/disc.h"

namespace rerun::shell {

class Editions {
public:
    // `running`: Disc::edition() of what the menus show, from `data` and, if there is one, `later`
    Editions(std::string running, std::filesystem::path data, std::filesystem::path later);

    const std::string& running() const { return running_; }
    bool has(std::string_view edition) const { return find(edition).has_value(); }
    // All that could have been played with, the running one first: for a recording that does not say it
    std::vector<std::string> all() const;
    // Opened anew, so that another thread can read from it. Throws FormatError when it is not there
    std::shared_ptr<const Disc> open(std::string_view edition) const;

private:
    struct Place {
        std::filesystem::path data, later;
    };
    std::optional<Place> find(std::string_view edition) const;
    std::string running_;
    Place own_;
    std::vector<std::pair<std::string, std::filesystem::path>> installed_;  // edition without a later one, folder
};

// Xbox, PlayStation 2 + PlayStation 3: for the page
std::string editionWords(std::string_view edition);

}  // namespace rerun::shell
