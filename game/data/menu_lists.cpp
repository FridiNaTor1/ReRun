#include "data/menu_lists.h"

#include <cstdlib>

#include "data/menu_rows.h"
#include "formats/small_files.h"
#include "match/characters.h"

namespace rerun {
std::vector<MenuRow> readMenuRows(Bytes data) {
    std::vector<std::string> lines(1);
    for (const uint8_t c : data) {
        if (c == '\n') lines.emplace_back();
        else if (c != '\r') lines.back() += static_cast<char>(c);
    }
    char* end = nullptr;
    const size_t count = std::strtoul(lines[0].c_str(), &end, 10);
    if (end == lines[0].c_str() || count > (lines.size() - 1) / 4) throw FormatError("invalid menu list length");
    std::vector<MenuRow> rows(count);
    size_t next = 1;
    for (auto& row : rows)
        for (auto& field : row) field = std::move(lines[next++]);
    return rows;
}

std::vector<ArenaEntry> readArenas(const Disc& disc) {
    std::vector<ArenaEntry> out;
    for (const auto& four : readMenuRows(disc.setting("levels.txt"))) {
        const size_t number = std::strtoul(four[2].c_str(), nullptr, 10);
        if (!number) throw FormatError("levels.txt: an arena without a number");
        out.push_back({four[0], std::strtoul(four[1].c_str(), nullptr, 10), number - 1, four[3]});
    }
    if (disc.later())  // Boss Bash is the only one that the Xbox lacks
        for (const ArenaEntry& a : readArenas(*disc.later()))
            if (match::isBossBash(a.world, a.place)) out.push_back(a);
    return out;
}

std::vector<CarEntry> readCars(const Disc& disc) {
    std::vector<CarEntry> out;
    for (const auto& four : readMenuRows(disc.setting("menu.txt"))) out.push_back({four[0], four[3]});
    return out;
}

}  // namespace rerun
