#include "words.h"

#include "platform/language.h"
#include "io/language.h"

#include <algorithm>

#include "assets.h"

namespace rerun::launcher {
namespace {

std::string_view fileText(std::string_view name) {
    const auto bytes = ui::asset(name);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}  // namespace

const std::vector<Language>& languages() {
    static const std::vector<Language> all = [] {
        std::vector<Language> out;
        for (const std::string_view name : ui::assetNames()) {
            if (!name.starts_with("lang/")) continue;
            Language one{"", "", std::string(name)};
            for (const TextRow& row : readWords(fileText(name)))
                if (row.key == "language_tag") one.tag = row.words;
                else if (row.key == "language_name") one.name = row.words;
            if (!one.tag.empty() && !one.name.empty()) out.push_back(std::move(one));
        }
        std::sort(out.begin(), out.end(), [](const Language& a, const Language& b) { return (a.tag == "en") != (b.tag == "en") ? a.tag == "en" : a.name < b.name; });
        return out;
    }();
    return all;
}

std::string languageFor(const std::string& wanted) {
    std::vector<std::string_view> available;
    for (const auto& one : languages()) available.push_back(one.tag);
    return chooseLanguage(wanted, available);
}

Words::Words() : catalogue_(readWords(fileText("lang/ENG.txt"))) {}

void Words::select(const std::string& tag) {
    for (const Language& one : languages())
        if (one.tag == languageTag(tag)) {
            tag_ = one.tag;
            catalogue_.select(tag_, tag_ == "en" ? std::string_view() : fileText(one.file));
        }
}

}  // namespace rerun::launcher
