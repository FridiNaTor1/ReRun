#pragma once
// A match as its setup and what every player did in every step: enough to play it again, down to the last bit. The hashes
// show the second in which a run went another way.
#include <cstdint>
#include <span>
#include <vector>

#include "io/byte_reader.h"
#include "match/driver.h"
#include "match/input.h"
#include "match/match.h"

namespace rerun::match {

struct Recording {
    static constexpr uint32_t kVersion = 11;
    static constexpr uint32_t kStepsPerHash = 30;

    MatchSetup setup;
    std::vector<PlayerInput> inputs;  // step by step, in each as many as there are players
    uint32_t steps = 0;
    // The match stood still in the menus for so many steps before step `at`: the music went on, and its beat with it
    struct Halt {
        uint32_t at = 0, steps = 0;
        bool operator==(const Halt&) const = default;
    };
    std::vector<Halt> halts;
    std::vector<DriverChange> changes;
    std::span<const DriverChange> drivers(uint32_t number) const;
    std::vector<uint64_t> hashes;     // World::hash() after every kStepsPerHash steps

    std::span<const PlayerInput> step(uint32_t number) const {
        return std::span(inputs).subspan(size_t{number} * setup.players.size(), setup.players.size());
    }
    void add(std::span<const PlayerInput> step) {
        inputs.insert(inputs.end(), step.begin(), step.end());
        steps++;
    }
};

std::vector<uint8_t> writeRecording(const Recording& recording);
Recording readRecording(Bytes file);  // throws FormatError

}  // namespace rerun::match
