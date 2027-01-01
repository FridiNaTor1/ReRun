#pragma once
// The file of a match that is kept: what was played (match/recording.h), with which program and which version of the game, who sat at this
// machine, what the host of another version has corrected, and how it ended. It is written in parts, each behind the ones before, so a match of
// an hour costs no more to keep than one of a minute, and one that breaks off still has all but the last part.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "io/byte_reader.h"
#include "match/recording.h"
#include "match/simulation.h"

namespace rerun::match {

// What is known from its first step on
struct ReplayAbout {
    uint32_t simulation = kSimulation;
    std::string program;         // that made it: 1.0.2
    std::string edition;         // Disc::edition(): ps2, xbox+ps3
    bool original = false;       // ArenaContent::Xbox
    uint64_t content = 0;        // digest of the arena and all that its match needs (online/content.h)
    bool online = false;
    std::vector<uint8_t> seats;  // the players at this machine; none for somebody who watched
    MatchSetup setup;

    bool operator==(const ReplayAbout&) const = default;
};

// By the host of another version, whose match goes its own way. It is applied after the step, as online/session/timeline.cpp does it
struct Correction {
    uint32_t steps = 0;          // that were done by then
    bool late = false;           // it came after the step's hash was taken
    std::vector<uint8_t> state;  // online/session/authority.h; empty: the match was not over yet for the host

    bool operator==(const Correction&) const = default;
};

struct ReplayEnd {
    bool over = false;                  // else somebody left, or the connection was gone
    std::optional<uint8_t> winner;      // the player's number; none when it is a computer's car
    std::vector<uint8_t> places;        // of the players, from 1; 0: none
    uint8_t cars = 0;
    std::optional<uint16_t> character;  // the winner's
    uint8_t team = 0;                   // that has won

    bool operator==(const ReplayEnd&) const = default;
};

struct Replay {
    ReplayAbout about;
    bool old = false;  // by 1.0.1 or an earlier one, which says nothing about itself
    Recording match;
    std::vector<Correction> corrections;  // in the order of their steps
    std::optional<ReplayEnd> end;
};

// What is new since the last part. `match` has the steps from `first` on, and only the halts, changes and hashes of these
struct ReplayPart {
    uint32_t first = 0;
    Recording match;  // its setup is not looked at
    std::vector<Correction> corrections;
};

std::vector<uint8_t> replayStart(const ReplayAbout& about);
std::vector<uint8_t> replayPart(const ReplayPart& part, size_t players);
std::vector<uint8_t> replayEnd(const ReplayEnd& end);

// Both forms: this one, and the recordings of 1.0.1 and earlier. Throws FormatError; parts that are missing at the end are none
Replay readReplay(Bytes file);

// What a list needs, without the steps
struct ReplayHead {
    ReplayAbout about;
    bool old = false;
    uint32_t steps = 0;
    std::optional<ReplayEnd> end;
};
ReplayHead readReplayHead(const std::filesystem::path& file);

// The same file without the players' names
std::vector<uint8_t> withoutNames(Bytes file);

}  // namespace rerun::match
