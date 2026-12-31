#pragma once
// The launcher's texts: launcher/lang/*.txt, part of the program. Every file there is a language that can be chosen.
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "io/catalogue.h"

namespace rerun::launcher {

struct Language {
    std::string tag, name, file;
};
const std::vector<Language>& languages();  // English first, then by name
// The one to begin with: `wanted` if there is one of that tag, else the first of the system's, else English
std::string languageFor(const std::string& wanted);

class Words {
public:
    Words();
    void select(const std::string& tag);
    const std::string& operator()(std::string_view key) const { return catalogue_[key]; }
    std::string operator()(std::string_view key, std::initializer_list<std::string> values) const { return fillText(catalogue_[key], values); }
    const std::string& tag() const { return tag_; }

private:
    Catalogue catalogue_;
    std::string tag_ = "en";
};

}  // namespace rerun::launcher
