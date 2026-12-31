#include "view/event_texts.h"

#include <array>
#include <string>

namespace rerun::view {

const std::string& eventName(const Texts& texts, match::Event event) {
    switch (event.variant) {
        case match::Variant::Teams: return texts[event.mode == pita::GameMode::Race ? "team_race" : "team_smacks"];
        case match::Variant::Coins: return texts["pickup"];
        case match::Variant::Usual: break;
    }
    return texts[event.mode == pita::GameMode::Smacks ? 0x2e : event.mode == pita::GameMode::Race ? 0x2f : 0x30];
}

const std::string& teamName(const Texts& texts, int team) { return texts["team." + std::to_string(team)]; }

uint32_t teamColour(int team) {
    constexpr std::array<uint32_t, match::kMostTeams> kColours{0xffff9a1f, 0xff5fa8ff, 0xfff0554a, 0xff6fcf4a, 0xfff4f0e6, 0xff2fb8a0, 0xffd9c48a, 0xff45d8f0,
                                                               0xffffe23c, 0xffb27af5, 0xffff8fc0, 0xffb9c4d0, 0xffc08a50, 0xffa4b03a, 0xffff62e4, 0xffb4ff8c};
    return kColours.at(static_cast<size_t>(team - 1));
}

std::string teamSign(int team) { return "ours-team" + std::to_string(team); }

}  // namespace rerun::view
