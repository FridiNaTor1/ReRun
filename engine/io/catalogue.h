#pragma once
// UTF-8 text shared by the launcher and the game. A row is key, source, words separated by tabs.
// Only the owner of the English table interprets source. Translations leave it empty.
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rerun {

struct TextRow {
    std::string key, source, words;
};

std::vector<TextRow> readWords(std::string_view file);
std::string fillText(std::string_view line, std::initializer_list<std::string> values);

class Catalogue {
public:
    explicit Catalogue(std::vector<TextRow> english);
    // Replace the previous language. Empty, missing or incompatible rows use English.
    void select(std::string_view language, std::string_view file);
    const std::string& operator[](std::string_view key) const;
    const std::string& english(std::string_view key) const;

private:
    using Table = std::map<std::string, std::string, std::less<>>;
    Table english_, translated_;
    std::string none_;
};

}  // namespace rerun
