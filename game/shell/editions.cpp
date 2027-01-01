#include "shell/editions.h"

#include <algorithm>
#include <array>
#include <system_error>
#include <utility>

namespace rerun::shell {
namespace {

namespace fs = std::filesystem;

// The launcher's folders, by what a match notices of them: the countries' discs of one version play alike
constexpr std::array<std::pair<const char*, const char*>, 7> kFolders{{{"ps2-eur", "ps2"}, {"ps3-eur", "ps3"}, {"ps3-usa", "ps3"}, {"xbox-usa", "xbox"}, {"xbox-eur", "xbox"}, {"gc-usa", "gc"}, {"gc-eur", "gc"}}};
constexpr std::array<std::pair<std::string_view, std::string_view>, 4> kNames{{{"xbox", "Xbox"}, {"gc", "GameCube"}, {"ps2", "PlayStation 2"}, {"ps3", "PlayStation 3"}}};

std::pair<std::string_view, std::string_view> halves(std::string_view edition) {
    const size_t at = edition.find('+');
    return {edition.substr(0, at), at == std::string_view::npos ? std::string_view() : edition.substr(at + 1)};
}

}  // namespace

Editions::Editions(std::string running, fs::path data, fs::path later) : running_(std::move(running)), own_{std::move(data), std::move(later)} {
    fs::path folder = own_.data.lexically_normal();
    if (!folder.has_filename()) folder = folder.parent_path();
    for (const auto& [name, edition] : kFolders) {
        const fs::path one = folder.parent_path() / name;
        std::error_code error;
        if (fs::exists(one / (std::string(".rerun-") + name), error)) installed_.emplace_back(edition, one);
    }
}

std::optional<Editions::Place> Editions::find(std::string_view edition) const {
    if (edition == running_) return own_;
    const auto [first, second] = halves(edition);
    const auto folder = [&](std::string_view of) -> fs::path {
        if (of.empty()) return {};
        const auto at = std::ranges::find(installed_, of, [](const auto& one) { return std::string_view(one.first); });
        if (at != installed_.end()) return at->second;
        const auto [own, later] = halves(running_);
        return of == own ? own_.data : of == later ? own_.later : fs::path();
    };
    Place out{folder(first), folder(second)};
    if (out.data.empty() || (!second.empty() && out.later.empty())) return std::nullopt;
    return out;
}

std::vector<std::string> Editions::all() const {
    std::vector<std::string> out{running_};
    for (const char* edition : {"ps2", "ps3", "xbox+ps3", "xbox+ps2", "gc+ps3", "gc+ps2", "xbox", "gc"})
        if (edition != running_ && has(edition)) out.push_back(edition);
    return out;
}

std::shared_ptr<const Disc> Editions::open(std::string_view edition) const {
    const auto place = find(edition);
    if (!place) throw FormatError("the version " + std::string(edition) + " is not installed");
    auto out = std::make_shared<Disc>(place->data);
    if (!place->later.empty()) out->addLater(Disc(place->later));
    return out;
}

std::string editionWords(std::string_view edition) {
    const auto word = [](std::string_view of) {
        const auto at = std::ranges::find(kNames, of, [](const auto& one) { return one.first; });
        return std::string(at == kNames.end() ? of : at->second);
    };
    const auto [first, second] = halves(edition);
    return second.empty() ? word(first) : word(first) + " + " + word(second);
}

}  // namespace rerun::shell
