#pragma once
// The original computes on the x87 with 53-bit registers (0x172550 sets the control word so) and keeps results in
// 32-bit memory. `f32` is such a place in memory: reading it gives a double, writing rounds. An expression over f32 and
// double therefore gives the original's bits, as long as a value is an f32 exactly where the original stores it.
// Contracted multiply-adds are off in the build; + - * / and sqrt are the same on every processor.
#include <cmath>
#include <cstdint>

namespace rerun::physics {

class f32 {
public:
    constexpr f32() = default;
    constexpr f32(double d) : v(static_cast<float>(d)) {}
    constexpr f32(float f) : v(f) {}
    constexpr f32(int i) : v(static_cast<float>(i)) {}
    constexpr operator double() const { return static_cast<double>(v); }
    constexpr float value() const { return v; }
    constexpr f32& operator+=(double d) { return *this = f32(static_cast<double>(v) + d); }
    constexpr f32& operator-=(double d) { return *this = f32(static_cast<double>(v) - d); }
    constexpr f32& operator*=(double d) { return *this = f32(static_cast<double>(v) * d); }

private:
    float v = 0;
};

// fsin, fcos, fpatan: good to about one unit of a double's last place, so rounding to f32 gives the same bits as the
// x87 but for about one argument in 2^28.
double sine(double x);
double cosine(double x);
double arcTangent(double y, double x);
struct SineCosine {
    double sine, cosine;
};
SineCosine sineCosine(double x);  // both in the time of one, the same bits
double arcCosine(double x);  // of -1 to 1, by the tangent as the original's library has it

// fistp in the default mode: to the nearest whole number, halves to the even one
inline int32_t toNearest(double x) {
    const double down = std::floor(x), rest = x - down;
    const auto whole = static_cast<int64_t>(down);
    return static_cast<int32_t>(rest > 0.5 || (rest == 0.5 && (whole & 1)) ? whole + 1 : whole);
}

}  // namespace rerun::physics
