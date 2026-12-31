#include "platform/language.h"

#include <SDL.h>

#include <algorithm>
#include <fstream>
#include <memory>

#include "io/file.h"
#include "io/language.h"
#include "platform/paths.h"

namespace rerun {
namespace {

std::filesystem::path preference() { return paths::profiles().parent_path() / "language.txt"; }

}  // namespace

std::string savedLanguage() {
    std::ifstream in(preference());
    std::string tag;
    in.width(64);
    in >> tag;
    return languageTag(tag);
}

bool saveLanguage(std::string_view tag) {
    const auto file = preference();
    auto fresh = file;
    fresh += ".new";
    const std::string line = languageTag(tag) + '\n';
    if (!writeFile(fresh, line.data(), line.size())) return false;
    std::error_code error;
    std::filesystem::rename(fresh, file, error);
    return !error;
}

std::string chooseLanguage(std::string_view wanted, std::span<const std::string_view> available) {
    const auto has = [&](std::string_view tag) { return std::ranges::find(available, tag) != available.end(); };
    if (auto tag = languageTag(wanted); !tag.empty() && has(tag)) return tag;
    const std::unique_ptr<SDL_Locale, decltype(&SDL_free)> all(SDL_GetPreferredLocales(), SDL_free);
    for (auto* one = all.get(); one && one->language; one++)
        if (auto tag = languageTag(one->language); has(tag)) return tag;
    return "en";
}

}  // namespace rerun
