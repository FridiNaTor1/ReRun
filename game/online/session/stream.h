#pragma once
// Every step and every player's samples are numbered from zero. The host
// never waits for a sample. A guest plays only the contiguous prefix.
#include <algorithm>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

#include "io/byte_reader.h"
#include "match/input.h"
#include "sim_rate.h"

namespace rerun::online::session {

struct Event {
    enum Kind : uint8_t { EndOpening, Leave, Computer, Return, Vote };  // Vote: this player wants the opening to end
    Kind kind;
    uint8_t player;
    bool drives() const { return kind != EndOpening && kind != Vote; }  // somebody else has the car from here on
    bool operator==(const Event&) const = default;
};

// The opening ends for all when half of the players who are there want it
struct SkipVote {
    size_t votes = 0, needed = 0;
    bool operator==(const SkipVote&) const = default;
};

struct Line {
    uint32_t step = 0;
    std::vector<match::PlayerInput> hands;
    std::vector<uint32_t> taken;  // per player, number of samples included through this step
    std::vector<Event> events;

    bool operator==(const Line&) const = default;
};

// After five seconds without input the car changes hands. The same window
// bounds the number of out-of-order samples or lines a receiver will store.
constexpr uint32_t kWindow = 5 * kStepsPerSecond;

class HostStream {
public:
    static constexpr uint32_t kMostWaiting = 3;  // samples
    explicit HostStream(size_t players);
    bool sample(size_t player, uint32_t number, match::PlayerInput input);
    // Validate all seats of a machine before accepting any part of a packet.
    bool sample(std::span<const size_t> seats, uint32_t number, std::span<const match::PlayerInput> inputs);
    // Events are chosen by the host. Only EndOpening can skip the opening.
    Line next(std::span<const Event> events = {});
    void resume(std::span<const Line> lines);
    const Line& last() const { return last_; }
    uint32_t cushion(size_t player) const { return cushions_.at(player).size; }
    // A machine without the time to look farther ahead would feel each sample that waits in its controls. It says how many it can hide
    void mayWait(size_t player, uint32_t most) { cushions_.at(player).most = std::min(most, kMostWaiting); }

private:
    // A guest's samples come one for each step, but not evenly. When one is late the last hands count again, and the ones after it would come two at a
    // time: a match that the guest has not foreseen. So as many as were late stay waiting from then on, and one is taken for each step. An even line
    // keeps none. What is not needed for `kCalm` steps goes, one at a time.
    static constexpr uint32_t kCalm = 20 * kStepsPerSecond;
    struct Cushion {
        uint32_t size = 0, most = kMostWaiting;
        uint32_t missed = 0;           // steps in a row without a new sample
        uint32_t least = kWindow, since = 0;  // the fewest that were left over, in so many steps
    };
    uint32_t left(size_t player, uint32_t ready);  // how many of the ready ones stay
    std::vector<Cushion> cushions_;
    std::vector<std::map<uint32_t, match::PlayerInput>> waiting_;
    std::vector<bool> away_;
    Line last_;
    uint32_t step_ = 0;
};

// One delta against the preceding line (all zeroes before step zero).
std::vector<uint8_t> encode(const Line& line, const Line* previous);

class GuestStream {
public:
    explicit GuestStream(size_t players);
    // A malformed or too distant line returns false and changes nothing.
    bool receive(Bytes packet);
    void discardGaps() { waiting_.clear(); }
    uint32_t certain() const { return static_cast<uint32_t>(lines_.size()); }
    const std::vector<Line>& lines() const { return lines_; }

private:
    size_t players_;
    std::vector<Line> lines_;
    std::map<uint32_t, std::vector<uint8_t>> waiting_;
};

}  // namespace rerun::online::session
