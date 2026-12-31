#include "world/noise.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "physics/space.h"
#include "world/random.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

// 256 ways and their order. The original makes them when it first needs them, with whatever its random numbers are then; here they are always the same
struct Ways {
    std::array<V3, 256> way;
    std::array<uint8_t, 257> order{};

    Ways() {
        Random random;
        const auto part = [&] { return static_cast<double>(random.next()) * static_cast<double>(3.051851e-05f); };  // 0 to 1: they all look the same way
        for (size_t i = 0; i < way.size(); i++) {
            double square = 0;
            do {
                const double x = part(), y = part();
                way[i] = {x, y, part()};
                square = dot(way[i], way[i]);
            } while (square > 1);
            way[i] = way[i] * (1.0 / std::sqrt(square));
            order[i] = static_cast<uint8_t>(i);
        }
        for (size_t i = 256; i > 0; i -= 2) std::swap(order[i], order[random.next() & 0xff]);
    }
    uint8_t after(uint8_t before, uint8_t cell) const { return order[static_cast<uint8_t>(before + cell)]; }
};

struct Place {
    uint8_t cell;
    f32 in;
    explicit Place(double at) {
        const int whole = static_cast<int>(at < 0 ? at - 1.0 : at);
        cell = static_cast<uint8_t>(whole), in = at - whole;
    }
    double eased() const { return (3.0 - in * 2.0) * in * in; }
};

double between(double from, double to, double part) { return from + (to - from) * part; }

}  // namespace

double noise(double x, double y, double z) {
    static const Ways ways;
    const Place px(x), py(y), pz(z);
    const auto corner = [&](int i, int j, int k) {
        const uint8_t at = ways.after(ways.after(ways.after(0, static_cast<uint8_t>(px.cell + i)), static_cast<uint8_t>(py.cell + j)), static_cast<uint8_t>(pz.cell + k));
        const V3& way = ways.way[at];
        return way.x * (px.in - i) + way.y * (py.in - j) + way.z * (pz.in - k);
    };
    const auto row = [&](int j, int k) { return between(corner(0, j, k), corner(1, j, k), px.eased()); };
    const auto sheet = [&](int k) { return between(row(0, k), row(1, k), py.eased()); };
    return std::clamp(between(sheet(0), sheet(1), pz.eased()) * 1.5 + 0.5, 0.0, 1.0);
}

}  // namespace rerun::world
