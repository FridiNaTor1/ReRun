#pragma once
// Four values at once for long rows of points: the same operations in the same order as one by one, with the same rounding (see number.h), so the
// same bits. The compiler turns them into whatever the processor has; GCC and Clang know them on every one.
#include <array>
#include <cstddef>
#include <cstring>

#include "physics/space.h"

namespace rerun::physics {

using Four = float __attribute__((vector_size(16)));  // in memory: f32
struct FourD {                                        // in a register
    using Two = double __attribute__((vector_size(16)));
    Two a, b;

#define RERUN_FOUR(op)                                                                                                \
    [[gnu::always_inline]] friend FourD operator op(const FourD& l, const FourD& r) { return {l.a op r.a, l.b op r.b}; } \
    [[gnu::always_inline]] friend FourD operator op(const FourD& l, double r) { return {l.a op r, l.b op r}; }           \
    [[gnu::always_inline]] friend FourD operator op(double l, const FourD& r) { return {l op r.a, l op r.b}; }
    RERUN_FOUR(+)
    RERUN_FOUR(-)
    RERUN_FOUR(*)
#undef RERUN_FOUR
};

[[gnu::always_inline]] inline FourD wide(const Four& f) {
    return {__builtin_convertvector(__builtin_shufflevector(f, f, 0, 1), FourD::Two), __builtin_convertvector(__builtin_shufflevector(f, f, 2, 3), FourD::Two)};
}
[[gnu::always_inline]] inline Four stored(const FourD& d) {
    using Half = float __attribute__((vector_size(8)));
    return __builtin_shufflevector(__builtin_convertvector(d.a, Half), __builtin_convertvector(d.b, Half), 0, 1, 2, 3);
}

// l < r ? l : r and l > r ? l : r of each
[[gnu::always_inline]] inline Four least(const Four& l, const Four& r) {
#ifdef __SSE__
    return __builtin_ia32_minps(l, r);
#else
    return l < r ? l : r;
#endif
}
[[gnu::always_inline]] inline Four most(const Four& l, const Four& r) {
#ifdef __SSE__
    return __builtin_ia32_maxps(l, r);
#else
    return l > r ? l : r;
#endif
}

// Four vectors, the same component beside each other
struct FourV3 {
    Four x, y, z;

    // Those from `p` on; past `count` the last one again
    [[gnu::always_inline]] FourV3(const V3* p, size_t count) {
        static_assert(sizeof(V3) == 12);
        std::array<V3, 4> few;
        if (count < 4) {
            for (size_t i = 0; i < 4; i++) few[i] = p[i < count ? i : count - 1];
            p = few.data();
        }
        std::array<Four, 3> m;
        std::memcpy(&m, p, sizeof m);  // xyzx yzxy zxyz
        const Four xy = __builtin_shufflevector(m[1], m[2], 2, 3, 5, 6), yz = __builtin_shufflevector(m[0], m[1], 1, 2, 4, 5);
        x = __builtin_shufflevector(m[0], xy, 0, 3, 4, 6);
        y = __builtin_shufflevector(yz, xy, 0, 2, 5, 7);
        z = __builtin_shufflevector(yz, m[2], 1, 3, 4, 7);
    }
    [[gnu::always_inline]] FourV3(const Four& a, const Four& b, const Four& c) : x(a), y(b), z(c) {}
    [[gnu::always_inline]] V3 operator[](size_t i) const { return V3(Vec3{x[i], y[i], z[i]}); }
};

}  // namespace rerun::physics
