#pragma once
// A match from its setup to its end: the world, a step for every set of inputs, and what is kept of it to play it again
// or taken from a recording. A step can be worked out on a thread of its own while pictures of the ones before are drawn:
// begin(), and once ready() finish(), which swaps what is seen and heard. Nothing that a picture reads is written meanwhile.
#include <atomic>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "match/deed.h"
#include "match/recording.h"
#include "world/picture.h"

namespace rerun {
class LevelData;
}
namespace rerun::world {
class World;
class Ending;
struct Heard;
struct Shaken;
struct Spoken;
}

namespace rerun::play {

class RunningMatch {
public:
    // `level` has the setup's arena and stays as it is until this is gone
    RunningMatch(const LevelData& level, const match::MatchSetup& setup);
    // Plays the recording; throws FormatError if it is of another arena
    RunningMatch(const LevelData& level, match::Recording recording);
    ~RunningMatch();
    RunningMatch(const RunningMatch&) = delete;
    RunningMatch& operator=(const RunningMatch&) = delete;

    // One input for each player; a recording does not look at them, and nothing moves after its end
    void step(std::span<const match::PlayerInput> inputs);
    // The same in two halves. Until finish() everything here is still that of the step before; world(), recording(), halted(),
    // showTable() and keep() wait for it: they throw std::logic_error between the two
    // With `here` the step is worked out on this thread before begin() returns: waking another takes a millisecond at times
    void begin(std::span<const match::PlayerInput> inputs, bool here = false);
    bool working() const { return works_; }  // begun and not finished
    bool ready() const { return phase_.load(std::memory_order_acquire) == Phase::Done; }  // finish() does not wait
    void finish();                           // nothing if no step is begun; throws what the step threw
    double worked() const;  // CPU seconds of the last finished step

    // From where the picture shows this player's car from the next step on. The simulation has one view for everybody, the original's (world/camera.h), so this changes
    // only `picture()`, and no two machines need agree on it. Not between begin() and finish()
    void lookFrom(size_t player, match::CarView view);
    // The match stood still while so many steps went by in the menus over it. The music does not, as in the original
    void halted(uint32_t steps);
    const world::Picture& picture() const;
    const world::World& world() const { return settled(), *world_; }  // for tools and tests; whatever changes a match comes in its setup, its inputs or halted()
    std::span<const world::Heard> heard() const;  // in the last step; until the next one
    std::span<const world::Spoken> spoken() const;
    const match::MatchResult& result() const;  // so far
    // How the players' pads shall shake after this step; nothing when a recording is played
    std::span<const world::Shaken> shaken() const;
    std::span<const match::Deed> deeds() const;  // of the players in the last step, the same from a recording
    void showTable() { settled(), atTable_ = true; }  // of the winner's scene: its camera goes back to where it began

    const match::MatchSetup& setup() const { return recording_.setup; }
    bool replays() const { return replays_; }
    bool over() const { return replays_ && steps() >= length_; }
    uint32_t steps() const;
    uint32_t length() const { return length_; }  // of a recording, in steps
    // The second in which a recording first went another way than when it was made
    std::optional<uint32_t> strayed() const;

    void keep() { settled(), keeps_ = true; }  // before the first step: every input is kept from now on
    const match::Recording& recording() const { return settled(), recording_; }

private:
    struct Seen;  // all that is known of a step outside
    enum class Phase { Rests, Works, Done, Ends };

    void start(const LevelData& level);
    void work(std::span<const match::PlayerInput> inputs);  // into `next_`
    void take();
    void showSides();
    void loop();
    void settled() const;

    std::unique_ptr<Seen> now_, next_;
    std::unique_ptr<world::World> world_;
    std::unique_ptr<world::Ending> ending_;  // when the match stands still
    bool atTable_ = false;
    struct Sides;
    std::unique_ptr<Sides> sides_;
    match::Recording recording_;
    uint32_t length_ = 0;
    bool replays_ = false, keeps_ = false;
    uint32_t steps_ = 0;
    size_t nextHalt_ = 0;
    std::optional<uint32_t> strayed_;

    bool works_ = false;
    std::vector<match::PlayerInput> inputs_;  // of the step that is begun
    std::exception_ptr thrown_;
    std::atomic<Phase> phase_{Phase::Rests};
    std::thread thread_;  // from the first begin() on
};

}  // namespace rerun::play
