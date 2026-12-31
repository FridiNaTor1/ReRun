#pragma once
// When the steps of a match are due, and which moment a picture shows.
//
// A step takes its inputs when it is due, always. A picture lies between the last two steps, so the newest must be there
// when the moment that it begins with is shown. Two ways:
// - The picture that finds a step due works it out first. Nothing is older than need be, and where a picture has the time
//   for that nobody sees it.
// - The match is shown a little later, by a step's work and a picture, and another thread works the step out meanwhile: no
//   picture waits for one. The inputs are as fresh as before when the step takes them; what comes of them is seen later by
//   that much, a step (1/30 s) at most.
// The second only on slow machines, where a step and its picture together take longer than 1/60 s; never because of a high rate:
// that the controls answer at once is worth more than a few late pictures at 240 a second.
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>

#include "sim_rate.h"

namespace rerun::play {

enum class Steps : uint8_t {
    Choose,
    Here,   // in the pictures
    Aside,  // on a thread of their own
};

class Pace {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr double kStep = 1.0 / kStepsPerSecond;

    explicit Pace(Clock::time_point now, Steps steps = Steps::Choose) : last_(now), way_(steps), delay_(steps == Steps::Aside ? kStep : 0) {}

    void picture(Clock::time_point now);  // the next one begins
    void restart(Clock::time_point now) { last_ = now; }
    void held(Clock::time_point now);     // after a long stop the world goes on from where it was: one step at most is due
    bool due(Clock::time_point now) const { return now - last_ >= length_; }
    Clock::time_point next() const { return last_ + length_; }
    void begun() { last_ += length_; }  // the step that was due
    // Online a guest goes along with the host's clock: its steps last a little shorter (above 1) or longer, and the motion stays even
    void tempo(double of) { length_ = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(kStep / of)); }
    void arrived(double seconds, bool aside);  // the picture has a new step, which was so much work; `aside`: of another thread
    void drawn();                       // the picture is on its way

    double delay() const { return delay_; }     // seconds that the match is shown later; 0: the first of the two ways
    // Whether the picture of now needs the step begun last
    bool needs(Clock::time_point now) const { return since(now) >= delay_; }
    // How far between two steps it lies, 0 to 1. `there`: the step begun last is one of the two
    float between(Clock::time_point now, bool there, double delay) const;

private:
    static constexpr Clock::duration kLength = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(kStep));
    static constexpr size_t kKept = 64;
    double since(Clock::time_point now) const { return std::chrono::duration<double>(now - last_).count(); }

    Clock::duration length_ = kLength;
    Clock::time_point last_;  // when the step begun last was due
    Clock::time_point before_{};
    std::array<double, kKept> steps_{}, works_{}, pictures_{};  // the last ones: a step's work, that of a picture with one in it, from picture to picture
    size_t step_ = 0, picture_ = 0;
    double worked_ = 0;  // Worked() when the picture began
    bool arrived_ = false;
    Steps way_;
    double delay_;
};

}  // namespace rerun::play
