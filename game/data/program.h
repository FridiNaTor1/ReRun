#pragma once
// The words that stand in the player's own copy of the original program, by their address there.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "data/disc.h"

namespace rerun {

// Addresses refer to Xbox USA. Xbox Europe translates known rows before reading them. The GameCube's program has its own, those of its USA version
class Program {
public:
    explicit Program(const Disc& disc);
    bool there() const { return !sections_.empty(); }
    std::optional<std::string> text(uint32_t address, bool wide) const;  // to its first 0, as UTF-8

private:
    struct Section {
        uint32_t address, file, size;
    };
    bool europe_ = false, gameCube_ = false;
    std::vector<uint8_t> file_;
    std::vector<Section> sections_;
};

// The linked PS2 and HD tables. No executable is needed for archive inspection.
class LaterProgram {
public:
    explicit LaterProgram(const Disc& disc);
    bool there() const { return rewards_ != 0; }
    std::optional<std::string> creditText(uint32_t address) const;
    // As in ArenaEntry, both indices start at zero. A slot containing -1 grants nothing.
    std::optional<std::array<int, 2>> arenaWeapons(size_t world, size_t place) const;

private:
    bool hd_ = false;
    size_t creditBase_ = 0, rewards_ = 0;
    std::vector<uint8_t> file_;
};

uint32_t littleEndian(Bytes data, size_t at, size_t bytes);  // what lies behind the end counts as 0
void appendUtf8(std::string& out, uint32_t letter);

}  // namespace rerun
