#pragma once
// What the drivers say. The three talkToMe.dat banks and the HD voices directory use the same line numbers.
// Reader in the original: 0x1efb80 (table), 0x1efda0 (which line).
#include <cstdint>
#include <vector>

#include "formats/wave.h"

namespace rerun {

class Disc;

class Speech {
public:
    static constexpr uint32_t kPlaces = 1088;
    static constexpr uint32_t kLinesPerDriver = 103;
    static constexpr uint32_t kEvents = 10;

    static Speech read(const Disc& disc);
    static Speech parse(std::vector<uint8_t> file);

    uint32_t driverCount() const;
    static uint32_t lineCount(uint32_t event);
    // Place of a line in the file's table
    static uint32_t place(uint32_t driver, uint32_t event, uint32_t line);
    bool has(uint32_t place) const { return place < places_.size() && places_[place].size; }
    Wave line(uint32_t place) const;

private:
    enum class Format { Xbox, Ps2, GameCube, Wave } format_ = Format::Xbox;
    struct Place {
        size_t offset = 0, size = 0;
    };
    std::vector<uint8_t> file_;
    std::vector<Place> places_;
};

}  // namespace rerun
