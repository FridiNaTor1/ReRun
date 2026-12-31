#include "platform/this_thread.h"

#include <chrono>
#include <ctime>
#ifdef _WIN32
#include <windows.h>
#endif

namespace rerun {
#ifdef _WIN32
namespace {
// Windows does not say how long a cycle of its count is: we work for half a millisecond and look. Pauses only make it too long, so the least of a
// few counts. 0: it does not count
double millisecondsPerCycle() {
    LARGE_INTEGER rate, from, to;
    QueryPerformanceFrequency(&rate);
    double least = 0;
    for (int i = 0; i < 8; i++) {
        ULONG64 before = 0, after = 0;
        QueryPerformanceCounter(&from);
        QueryThreadCycleTime(GetCurrentThread(), &before);
        do QueryPerformanceCounter(&to);
        while ((to.QuadPart - from.QuadPart) * 2000 < rate.QuadPart);
        if (!QueryThreadCycleTime(GetCurrentThread(), &after) || after <= before) continue;
        const double each = static_cast<double>(to.QuadPart - from.QuadPart) * 1e3 / static_cast<double>(rate.QuadPart) / static_cast<double>(after - before);
        if (!least || each < least) least = each;
    }
    return least;
}
}  // namespace
#endif

double threadMilliseconds() {
#ifdef _WIN32
    static const double perCycle = millisecondsPerCycle();  // GetThreadTimes only counts in 15.6 ms
    ULONG64 cycles = 0;
    if (perCycle > 0 && QueryThreadCycleTime(GetCurrentThread(), &cycles)) return static_cast<double>(cycles) * perCycle;
#elif defined(CLOCK_THREAD_CPUTIME_ID)
    timespec t{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0)
        return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) * 1e-6;
#endif
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace rerun
