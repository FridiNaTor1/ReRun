#pragma once
// The player's numbered CelText.txt entries have the keys cel.0, cel.1, ... in a translation.
// The program's words and ours use the names in game/data/text/port-ENG.txt.
#include <optional>

#include "data/disc.h"
#include "io/catalogue.h"

namespace rerun {

// The original numbering differs between Xbox, Overdrive and HD.
std::vector<std::string> readCelText(Bytes data);
std::vector<std::string> readDiscTexts(const Disc& disc, std::string_view language = "en");

class Texts {
public:
    explicit Texts(const Disc& disc, std::string_view language = "en");
    void select(std::string_view language);  // as tagOf takes it; English when there is none
    const std::string& language() const { return language_; }

    struct Language {
        std::string tag, name;  // `de`, and what its speakers call it
    };
    static const std::vector<Language>& languages();  // English first, then by name
    // Which of them is meant: `de_DE.UTF-8` is `de`, every Norwegian is `nb`. Empty: none
    static std::string tagOf(std::string_view language);
    const std::string& gateHint(int number) const;  // PS2 0x16e to 0x177
    std::string driverName(std::string_view name) const;

    const std::string& operator[](int number) const;
    const std::string& operator[](std::string_view key) const { return words_[key]; }

    // Keep the identity of the automatic profile when the displayed name changes.
    const std::string& quickSave() const { return quickSave_; }
    const std::string& profileName(const std::string& name) const { return name == quickSave() ? words_["quick_save"] : name; }

    // The port's own words, for when the files of the game are not there or not whole
    static std::string without(std::string_view language, std::string_view key);

    static std::string fill(std::string_view line, std::initializer_list<std::string> values) { return fillText(line, values); }

private:
    Catalogue words_;
    std::optional<Disc> later_;
    std::vector<std::string> hints_;
    std::vector<std::string> lines_;
    std::string quickSave_, language_;
};

// As the pages write their buttons: capitals in the fifteen menu languages
std::string capitals(std::string_view text);

}  // namespace rerun
