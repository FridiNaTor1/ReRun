#pragma once
// Which thread is this? Never 0; no other thread that lives has the same number.
#include <cstdint>

namespace rerun {
inline uintptr_t ThisThread() {
    static thread_local char mark;
    return reinterpret_cast<uintptr_t>(&mark);
}

// Milliseconds that this thread has worked: other programs on the same processor don't count. Where that isn't known, the clock's
double threadMilliseconds();
inline double Worked() { return threadMilliseconds() * 1e-3; }  // the same in seconds
}  // namespace rerun
