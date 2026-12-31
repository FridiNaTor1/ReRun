#include "view/bend.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace rerun::view {
namespace {

// Where each coefficient goes: the powers of u, v and w (physics::evaluate)
constexpr uint8_t at(int u, int v, int w) { return static_cast<uint8_t>(9 * u + 3 * v + w); }
constexpr uint8_t kCubic = 27;  // u^3
constexpr uint8_t kStraight[] = {at(0, 0, 0), at(1, 0, 0), at(0, 1, 0), at(0, 0, 1)};
constexpr uint8_t kCurved[] = {at(0, 0, 0), at(1, 0, 0), at(0, 1, 0), at(0, 0, 1), at(2, 0, 0), at(1, 1, 0), at(1, 0, 1), kCubic};
constexpr uint8_t kSheet[] = {at(0, 0, 0), at(1, 0, 0), at(0, 1, 0), at(0, 0, 1), at(2, 0, 0),
                              at(0, 2, 0), at(1, 1, 0), at(2, 1, 0), at(1, 2, 0), at(2, 2, 0)};
constexpr uint8_t kTube[] = {at(0, 0, 0), at(0, 1, 0), at(0, 0, 1), at(1, 0, 0), at(1, 1, 0), at(1, 0, 1), at(2, 0, 0), at(2, 1, 0), at(2, 0, 1)};
constexpr uint8_t kBeam[] = {at(0, 0, 0), at(0, 1, 0), at(0, 0, 1), at(0, 1, 1), at(1, 0, 0), at(1, 1, 0),
                             at(1, 0, 1), at(1, 1, 1), at(2, 0, 0), at(2, 1, 0), at(2, 0, 1), at(2, 1, 1)};

std::span<const uint8_t> powersOf(uint8_t kind) {
    using physics::SoftForm;
    switch (kind) {
        case SoftForm::Straight: return kStraight;
        case SoftForm::Curved: return std::span(kCurved).first(7);
        case SoftForm::Cubic: return kCurved;
        case SoftForm::Sheet: return kSheet;
        case SoftForm::Tube: return kTube;
        case SoftForm::Beam: return kBeam;
        default: return {};  // Block and RoundBlock: in this very order
    }
}

}  // namespace

Bend bendOf(physics::SoftForm form, std::span<const physics::V3> coefficients) {
    if (coefficients.size() != form.points()) throw std::runtime_error("a bent frame with " + std::to_string(coefficients.size()) + " coefficients");
    const std::span<const uint8_t> powers = powersOf(form.kind);
    Bend out{};
    out[0][3] = static_cast<float>(form.axis);
    for (size_t n = 0; n < coefficients.size(); n++) {
        const size_t to = powers.empty() ? n : powers[n];
        for (size_t i = 0; i < 3; i++) (to == kCubic ? out[1 + i][3] : out[to][i]) = coefficients[n][static_cast<int>(i)];
    }
    return out;
}

Bend moved(const Bend& bend, const Transform& from, const Transform& to) {
    const auto turn = [&](const Vec3& v) { return to.turn({dot(v, from.axis[0]), dot(v, from.axis[1]), dot(v, from.axis[2])}); };
    const auto put = [](std::array<float, 4>& row, const Vec3& v) { std::copy(v.begin(), v.end(), row.begin()); };
    Bend out = bend;
    for (std::array<float, 4>& row : out) put(row, turn({row[0], row[1], row[2]}));
    put(out[0], to.position + turn(Vec3{bend[0][0], bend[0][1], bend[0][2]} - from.position));
    const Vec3 cubic = turn({bend[1][3], bend[2][3], bend[3][3]});
    for (size_t i = 0; i < 3; i++) out[i + 1][3] = cubic[i];
    return out;
}

Vec3 bentPlace(const Bend& bend, const Vec3& p) {
    const auto axis = static_cast<size_t>(bend[0][3]);
    const float u = p[axis], v = p[(axis + 1) % 3], w = p[(axis + 2) % 3];
    Vec3 out;
    for (size_t i = 0; i < 3; i++) {
        const auto ofU = [&](size_t n) {
            const auto ofV = [&](size_t m) { return (bend[m + 2][i] * w + bend[m + 1][i]) * w + bend[m][i]; };
            return (ofV(n + 6) * v + ofV(n + 3)) * v + ofV(n);
        };
        out[i] = ((bend[1 + i][3] * u + ofU(18)) * u + ofU(9)) * u + ofU(0);
    }
    return out;
}

}  // namespace rerun::view
