#include "platform/pages.h"

#include <new>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace rerun::pages {

std::byte* reserve(size_t bytes) {
#ifdef _WIN32
    void* at = VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_NOACCESS);
    if (!at) throw std::bad_alloc();
#else
    void* at = mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (at == MAP_FAILED) throw std::bad_alloc();
#endif
    return static_cast<std::byte*>(at);
}

void enable(std::byte* at, size_t bytes) {
#ifdef _WIN32
    if (!VirtualAlloc(at, bytes, MEM_COMMIT, PAGE_READWRITE)) throw std::bad_alloc();
#else
    if (mprotect(at, bytes, PROT_READ | PROT_WRITE)) throw std::bad_alloc();
#endif
}

void discard(std::byte* at, size_t bytes) noexcept {
#ifdef _WIN32
    VirtualFree(at, bytes, MEM_DECOMMIT);
#else
    // New pages in their place: only Linux's MADV_DONTNEED empties them, a Mac's leaves what was there
    if (mmap(at, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) mprotect(at, bytes, PROT_NONE);
#endif
}

}  // namespace rerun::pages
