#pragma once
#include <cstddef>

namespace rerun::pages {

// Reserve addresses once. Make subranges writable as they grow, and give the pages
// back without losing the addresses. Offsets and lengths are multiples of 1 MiB.
std::byte* reserve(size_t bytes);
void enable(std::byte* at, size_t bytes);
void discard(std::byte* at, size_t bytes) noexcept;

}  // namespace rerun::pages
