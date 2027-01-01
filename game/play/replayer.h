#pragma once
// A kept match for somebody who watches it: a thread of its own plays it again a few steps ahead, and can go to any other step. What it has passed
// is kept every ten seconds (world/memory.h): 6 MB for seven cars and 15 for sixty-four, copied in under a millisecond, while playing those ten
// seconds again takes 0.05 and 0.6 s on a desktop. So a jump begins at the last one of these before it.
//
// Before the first picture it goes through the beginning unseen, and through all of it when the file does not say that it was made by these rules:
// whether a match still goes as it did shows only when it is played.
#include <array>
#include <condition_variable>
#include <deque>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "match/deed.h"
#include "match/replay_file.h"
#include "sim_rate.h"
#include "world/camera.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun {
class LevelData;
}
namespace rerun::online::session {
class Effects;
class Retrace;
}

namespace rerun::play {

// After one step: all that is seen and heard of it
struct Moment {
    uint32_t step = 0;    // of the match; in the winner's scene it stays at the last one
    uint32_t scene = 0;   // steps of the winner's scene, from 1
    world::Picture picture;
    std::vector<world::Heard> heard;
    std::vector<world::Spoken> spoken;
    match::MatchResult result;
    // The other views of the one who is watched (match::CarView), for those who want them
    std::optional<size_t> player;
    std::array<std::optional<world::SeenCamera>, match::kCarViews> views;
    std::optional<world::SeenCamera> above;  // ours: from high over the car
};

class Replayer {
public:
    static constexpr uint32_t kEvery = 10 * kStepsPerSecond;  // between two kept states, as long as there is room
    static constexpr uint32_t kUnseen = 10 * kStepsPerSecond;  // are played before the first picture
    static constexpr size_t kAhead = 8;                        // steps worked out before they are shown

    enum class Stand { Checks, Plays, Strays, Fails };

    // `whole`: all of it is played unseen first. `room`: bytes for kept states
    Replayer(std::shared_ptr<const LevelData> level, match::Replay replay, bool whole, size_t room = size_t{256} << 20);
    ~Replayer();
    Replayer(const Replayer&) = delete;
    Replayer& operator=(const Replayer&) = delete;

    Stand stand() const;
    float checked() const;                    // 0 to 1, of what is played unseen first
    std::optional<uint32_t> strayed() const;  // the second in which it went another way
    std::string error() const;

    // The next one; nothing as long as it is not worked out, or none comes any more (ends()). It stays as it is until the next call that gives one
    Moment* take();
    size_t waiting() const;                   // so many can be taken now
    bool ends() const;                        // nothing comes after what was taken: the match broke off, or went another way
    void go(uint32_t step);                   // take() gives this one next, from 1 on
    std::optional<float> going() const;       // how far it has come on the way there, 0 to 1
    void watch(size_t player);                // whose other views are wanted
    void showTable();                         // of the winner's scene

    uint32_t length() const;                  // in steps, to the end of the match
    const match::Replay& replay() const { return replay_; }
    size_t states() const;                    // that are kept now, for the tests

private:
    struct Aside;
    void run();
    void work();
    bool check();
    void travel(uint32_t step, uint64_t order);
    void advance();                           // one step unseen
    void produce(Moment& moment);
    void hold();
    void note();
    bool cancelled(uint64_t order) const;

    std::shared_ptr<const LevelData> level_;
    const match::Replay replay_;
    const bool whole_;
    const size_t room_;

    // Of the thread alone
    std::unique_ptr<online::session::Retrace> match_;
    std::unique_ptr<online::session::Effects> effects_;
    std::map<uint32_t, size_t> kept_;  // by the step: the slot
    std::vector<size_t> spare_;
    size_t slots_ = 0;
    std::unique_ptr<Aside> aside_;
    uint32_t scene_ = 0;

    // Of both
    mutable std::mutex lock_;
    std::condition_variable wake_;
    Stand stand_ = Stand::Checks;
    float checked_ = 0, way_ = 0;
    std::optional<uint32_t> strayed_;
    std::string error_;
    std::deque<std::unique_ptr<Moment>> ready_, free_;
    std::unique_ptr<Moment> out_;
    uint32_t length_ = 0;
    std::optional<uint32_t> wanted_;
    uint64_t order_ = 0;      // another one: what is on its way counts for nothing
    size_t player_ = 0, states_ = 0;
    bool travels_ = false, last_ = false, atTable_ = false, stops_ = false;
    std::thread thread_;
};

}  // namespace rerun::play
