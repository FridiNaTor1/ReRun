#pragma once
// A match that can go back (world::Memory) takes everything new from memory of its own. What is kept for longer than the match, though first asked for
// within it, is made while an OutsideMatch lives
#include <utility>

namespace rerun {

inline constinit thread_local void* matchMemory = nullptr;  // of the match that this thread is making or stepping (world/memory.cpp)

class OutsideMatch {
    void* before_ = std::exchange(matchMemory, nullptr);

public:
    OutsideMatch() = default;
    ~OutsideMatch() { matchMemory = before_; }
    OutsideMatch(const OutsideMatch&) = delete;
    OutsideMatch& operator=(const OutsideMatch&) = delete;
};

}  // namespace rerun
