#include "play/measure.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

#include "platform/frame_pacer.h"
#include "platform/this_thread.h"
#include "platform/vk_display.h"
#include "play/pace.h"
#include "play/running_match.h"

namespace rerun::play {
namespace {

using Clock = Pace::Clock;

double since(Clock::time_point then) { return std::chrono::duration<double, std::milli>(Clock::now() - then).count(); }

// The middle one, and what only one in ten and one in a hundred takes longer than
void print(const char* what, std::vector<double> all) {
    if (all.empty()) return;
    std::sort(all.begin(), all.end());
    const auto at = [&](double part) { return all[static_cast<size_t>(part * static_cast<double>(all.size() - 1))]; };
    std::printf("%-46s %7.3f %7.3f %7.3f %7.3f  (%zu)\n", what, at(0.5), at(0.9), at(0.99), all.back(), all.size());
}

}  // namespace

bool measure(const Measured& match, const Measure& how) {
    const int first = how.rate * 5;  // until everything is loaded, the processors are awake and the pace is found
    std::vector<double> steps, records, commands, graphics, work, whole, taken, seen;
    vk::measure(true);
    FramePacer pacer;
    Pace pace(Clock::now(), how.steps);
    Clock::time_point due{};
    int late = 0, repeated = 0;
    bool aside = false;  // the step begun last is worked out on the other thread
    bool fresh = false;  // the newest inputs have not been seen yet
    for (int picture = 0; picture < how.pictures + first; picture++) {
        const bool counts = picture >= first;
        const Clock::time_point start = Clock::now();
        const double before = Worked();
        pace.picture(start);
        const auto arrive = [&] {
            const double a = Worked();
            const RunningMatch& running = match.arrive();
            pace.arrived(running.worked(), aside);
            if (counts) steps.push_back(running.worked() * 1e3), records.push_back((Worked() - a) * 1e3);
        };
        while (pace.due(Clock::now())) {
            if (match.working()) arrive();
            due = pace.next();
            if (counts) taken.push_back(since(due));
            match.step(!(aside = pace.delay() > 0));
            pace.begun();
            fresh = true;
        }
        const bool needed = match.working() && pace.needs(Clock::now());
        if (match.working() && (!aside || (needed && match.ready()))) arrive();
        const float between = pace.between(Clock::now(), !match.working(), pace.delay());
        repeated += counts && needed && match.working();
        match.show(between);
        const double a = Worked();
        if (!vk::frame()) return false;
        if (!match.working() && between > 0 && fresh) {
            fresh = false;
            if (counts) seen.push_back(since(due));
        }
        pace.drawn();
        if (counts) {
            commands.push_back((Worked() - a) * 1e3), work.push_back((Worked() - before) * 1e3), whole.push_back(since(start));
            if (vk::times().graphics >= 0) graphics.push_back(vk::times().graphics);
            late += work.back() * how.rate > 1000;
        }
        pacer.Wait(how.rate);
    }
    std::printf("%d pictures a second, the match shown %.1f ms later at the end\n%-46s %7s %7s %7s %7s\n", how.rate, pace.delay() * 1e3, "milliseconds", "middle", "90 %", "99 %", "most");
    print("a step of the match (30 a second), work", steps);
    print("  what it draws, written down, work", records);
    print("a picture's commands, work", commands);
    print("a picture's work, with a step's if it has one", work);
    print("a picture on the graphics side", graphics);
    print("by the clock: a picture", whole);
    print("  a step takes the inputs after it is due", taken);
    print("  a picture that moves with them is done", seen);
    std::printf("%d of %zu pictures have more work than time, %d are the one before again\n", late, work.size(), repeated);
    return true;
}

}  // namespace rerun::play
