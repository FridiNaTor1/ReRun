#pragma once
#include <deque>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "match/deed.h"
#include "match/recording.h"
#include "match/replay_file.h"
#include "online/session/effects.h"
#include "online/session/stream.h"
#include "world/memory.h"
#include "online/session/authority.h"
#include "world/ending.h"
#include "world/picture.h"

namespace rerun::online::session {

// One machine's match. Predictions are disposable. Only certain steps
// contribute to the recording, checksums, achievements and scores.
class Timeline {
public:
    Timeline(const LevelData& data, const match::MatchSetup& setup);

    // Number returned is the one sent to HostStream::sample.
    uint32_t press(size_t player, match::PlayerInput input);
    // Clear outputs once before advancing the display, even if there are
    // zero or several simulation steps in that frame. Without one the picture
    // is shown again, and nothing goes its last way a second time.
    void beginFrame();
    void certain(std::span<const Line> lines, bool silent = false);
    // Afterwards picture() is one that may be changed for the eye, also with no step ahead
    void ahead(uint32_t steps);
    // One step of the winner's scene, once the match is over. Only the music goes on, nothing here is agreed on with the others.
    // It begins where this player's camera stands. showOf(): it goes round another car than the winner's
    void celebrate(std::optional<size_t> player);
    void showOf(size_t standing) { shown_ = standing; }
    void showTable() { atTable_ = true; }
    uint32_t steps() const { return recording_.steps; }
    const match::Recording& recording() const { return recording_; }
    // What a host of another version has changed in the steps since the last call. Without it the recording goes another way
    std::vector<match::Correction> takeCorrections() { return std::exchange(corrections_, {}); }
    uint32_t repairs() const { return repairs_; }  // so often the whole recording was replaced by the right one
    const match::MatchResult& result() const { return result_; }
    std::span<const match::Deed> deeds() const { return deeds_; }  // since beginFrame
    const Effects& effects() const { return effects_; }
    const world::Picture& picture() const { return aside_ ? ahead_ : certain_; }

private:
    struct Local {
        uint32_t first = 0;
        std::deque<match::PlayerInput> hands;
    };

    friend class Session;
    friend struct TimelineTest;
    void correct(Timeline& replay);
    void late(const Authority& state);  // the host's last word, when this machine already stands there
    void commit(std::span<const Line> lines, bool silent, std::map<uint32_t, Authority>* updates, uint32_t* through);
    std::unique_ptr<world::Memory> memory_;
    Effects effects_;
    std::vector<Local> local_;
    std::vector<match::PlayerInput> last_;
    match::Recording recording_;
    std::vector<match::Correction> corrections_;
    uint32_t repairs_ = 0;
    match::MatchResult result_;
    std::vector<match::Deed> deeds_;
    world::Picture certain_, ahead_;
    bool predicted_ = false, aside_ = false;  // the memory is ahead; the picture shown is ahead_
    std::unique_ptr<world::Ending> ending_;  // refers to what is in memory_
    std::optional<size_t> shown_;
    bool atTable_ = false;

    void keep();
    void restore();
};

}  // namespace rerun::online::session
