#include "play/pace.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "platform/log.h"
#include "platform/this_thread.h"

namespace rerun::play {

void Pace::picture(Clock::time_point now) {
    if (before_ != Clock::time_point{}) pictures_[picture_++ % kKept] = std::chrono::duration<double>(now - before_).count();
    before_ = now, worked_ = Worked();
}

void Pace::held(Clock::time_point now) {
    if (now - last_ > std::chrono::milliseconds(250)) last_ = now - length_;
}

void Pace::arrived(double seconds, bool aside) {
    steps_[step_ % kKept] = seconds, works_[step_ % kKept] = aside ? seconds : 0;
    arrived_ = true;
}

// The numbers are ours
void Pace::drawn() {
    if (!std::exchange(arrived_, false)) return;
    works_[step_ % kKept] += Worked() - worked_;
    if (++step_ % kKept || picture_ < kKept || way_ == Steps::Here) return;
    const auto at = [](std::array<double, kKept> all, size_t place) {
        std::nth_element(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(place), all.end());
        return all[place];
    };
    constexpr size_t kMost = kKept - 6;  // what is longer only now and then does not count
    constexpr double kFits = 1.0 / 60;
    const double before = delay_, work = at(works_, kMost);
    const double wanted = std::min(kStep, at(steps_, kMost) + at(pictures_, kKept / 2) + 0.001);  // the other thread has to wake up as well
    if (way_ == Steps::Choose && work < kFits * (delay_ > 0 ? 0.8 : 1)) delay_ = 0;
    else if (std::abs(wanted - delay_) > 0.001) delay_ = wanted;
    if (!before != !delay_) log::print("the match's steps on %s, shown %.1f ms later", delay_ > 0 ? "a thread of their own" : "the pictures' thread", delay_ * 1e3);
}

float Pace::between(Clock::time_point now, bool there, double delay) const {
    const double at = (since(now) - delay) / std::chrono::duration<double>(length_).count() + (there ? 0 : 1);
    return static_cast<float>(std::clamp(at, 0.0, 1.0));
}

}  // namespace rerun::play
