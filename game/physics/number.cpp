#include "physics/number.h"

namespace rerun::physics {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 1.57079632679489661923;
constexpr double kHalfPiLow = 6.12323399573676603587e-17;  // half pi less the double above

// Taylor's series on [-pi/4, pi/4]; what is left out is below 1e-19
double sinePart(double x) {
    const double z = x * x;
    double s = 0;
    for (int n = 16; n >= 2; n -= 2) s = -(1 + s) * z / (n * (n + 1));
    return x + x * s;
}

double cosinePart(double x) {
    const double z = x * x;
    double s = 0;
    for (int n = 17; n >= 3; n -= 2) s = -(1 + s) * z / (n * (n + 1));
    // 1 - z/2 + z/2 * (small): the large terms last, with the rounding of 1 - z/2 put back
    const double h = 0.5 * z, w = 1 - h;
    return w + (((1 - w) - h) - h * s);
}

// Both of them beside each other: the same operations in the same order
SineCosine bothParts(double x) {
    using Two = double __attribute__((vector_size(16)));
    static constexpr double divisors[8][2] = {{16 * 17, 17 * 18}, {14 * 15, 15 * 16}, {12 * 13, 13 * 14}, {10 * 11, 11 * 12}, {8 * 9, 9 * 10}, {6 * 7, 7 * 8}, {4 * 5, 5 * 6}, {2 * 3, 3 * 4}};
    const double z = x * x;
    Two s{0, 0};
    for (const auto& d : divisors) s = -(1.0 + s) * z / Two{d[0], d[1]};
    const double h = 0.5 * z, w = 1 - h;
    return {x + x * s[0], w + (((1 - w) - h) - h * s[1])};
}

// x less the nearest multiple of half pi
double reduced(double x, int64_t& quarter) {
    quarter = static_cast<int64_t>(std::floor(x / kHalfPi + 0.5));
    if (quarter == 0) return x;
    // half pi in three pieces, the first two of 33 bits: their products with quarters below 2^20 are exact
    constexpr double a = 1.57079632673412561417e+00, b = 6.07710050630396597660e-11, c = 2.02226624879595063154e-21;
    const auto n = static_cast<double>(quarter);
    return ((x - n * a) - n * b) - n * c;
}

double arcTangentOf(double t) {  // 0 <= t <= 1
    // Nearest of nine angles k * pi / 32, whose tangents are exact enough as doubles
    static constexpr double tangent[9] = {0, 0.098491403357164253077, 0.19891236737965800691, 0.30334668360734240170,
                                          0.41421356237309504880, 0.53451113595079157160, 0.66817863791929891999,
                                          0.82067879082866033097, 1};
    int k = 0;
    while (k < 8 && t > 0.5 * (tangent[k] + tangent[k + 1])) k++;
    const double r = (t - tangent[k]) / (1 + t * tangent[k]), z = r * r;
    static constexpr double parts[7] = {1.0 / 15, 1.0 / 13, 1.0 / 11, 1.0 / 9, 1.0 / 7, 1.0 / 5, 1.0 / 3};
    double s = 0;
    for (const double part : parts) s = z * (part - s);
    return k * (kPi / 32) + (r - r * s);
}

}  // namespace

double sine(double x) {
    if (x == 0) return x;  // the sign of a zero stays
    int64_t q;
    const double r = reduced(x, q);
    const double s = (q & 1) ? cosinePart(r) : sinePart(r);
    return (q & 2) ? -s : s;
}

double cosine(double x) {
    int64_t q;
    const double r = reduced(x, q);
    const double c = (q & 1) ? sinePart(r) : cosinePart(r);
    return ((q + 1) & 2) ? -c : c;
}

SineCosine sineCosine(double x) {
    if (x == 0) return {x, 1};
    int64_t q;
    const SineCosine part = bothParts(reduced(x, q));
    const double s = (q & 1) ? part.cosine : part.sine, c = (q & 1) ? part.sine : part.cosine;
    return {(q & 2) ? -s : s, ((q + 1) & 2) ? -c : c};
}

double arcTangent(double y, double x) {
    const double ay = std::fabs(y), ax = std::fabs(x);
    double a;
    if (ay == 0 && ax == 0)
        a = 0;
    else if (ay <= ax)
        a = arcTangentOf(ay / ax);
    else
        a = kHalfPi - (arcTangentOf(ax / ay) - kHalfPiLow);
    if (std::signbit(x)) a = kPi - (a - 2 * kHalfPiLow);
    return std::signbit(y) ? -a : a;
}

double arcCosine(double x) { return arcTangent(std::sqrt((1 - x) * (1 + x)), x); }

}  // namespace rerun::physics
