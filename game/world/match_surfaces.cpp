#include "world/match_surfaces.h"

#include <zlib.h>

namespace rerun::world {
namespace {

// The group changes go from Xbox to HD. Surface names, sounds and
// stickiness stay with the installation. Changed damage factors on HD
// are all 1/4, including on surfaces with a different ratio.
struct Surface {
    uint8_t index;
    int friction, bounce;
    float xboxRatio, hdRatio, xboxDamage;
};

constexpr Surface kSurfaces[] = {
    { 0, -1,  0,      0,      1,      0},
    { 1,  0, -2,      0,  0.25f,      1},
    { 2,  0,  0,      0,  0.25f,      0},
    { 3,  0,  0,      0,  0.25f,      0},
    { 8,  0,  0,      0,  0.25f,      1},
    { 9,  0, -2,      0,  0.25f,      0},
    {10,  0,  0,      0,  0.25f,      0},
    {11,  0,  0,   0.5f,      1, 0.325f},
    {12,  0,  0,      0,  0.25f,      0},
    {13,  0,  0,      0,  0.25f,      1},
    {14,  2, -1,      0,  0.25f,      0},
    {15,  2,  0,      0,      1,      0},
    {16,  0,  0,      0,  0.25f,      0},
    {17,  0,  0,      0,  0.25f,      0},
    {18,  0,  0,      0,  0.25f,      0},
    {19,  0,  0,      0,  0.25f,      0},
    {20,  1,  0,      0,  0.25f,      0},
    {21,  0,  0,   0.5f,      1, 0.325f},
    {22, -3, -2,      0,  0.25f,      0},
    {23,  0,  0,      0,  0.25f,      0},
    {24,  2,  2,      0,  0.25f,      0},
    {25,  0,  0,      0,  0.25f,      0},
    {26,  0,  0,   0.5f,      1,      0},
    {29,  1,  0,      0,  0.25f,      0},
    {30,  0,  0,   0.1f,   0.1f,      0},
    {31,  0,  0,  0.25f,  0.25f, 0.325f},
};

struct Pair {
    uint8_t a, b;
    float xbox, hd;
};

constexpr Pair kFriction[] = {
    {2, 0, 1.5f, 1}, {3, 0, 1.5f, 1}, {4, 0, 4, 1}, {4, 3, 1.5f, 1}, {4, 4, 1.5f, 1},
    {5, 0, 1.5f, 1}, {5, 2, 1.5f, 0.5f}, {5, 3, 1.5f, 0.5f}, {5, 4, 1.5f, 1}, {5, 5, 1.5f, 0.25f},
};
constexpr Pair kBounce[] = {
    {2, 2, 1.125f, 1}, {4, 0, 1.1f, 0.75f}, {4, 1, 1.1f, 1}, {4, 2, 1.1f, 1}, {4, 3, 1.1f, 1}, {4, 4, 1.1f, 1},
};

}  // namespace

void matchSurfaces(physics::Materials& materials, std::string_view source, bool overdrive) {
    if (materials.list.size() != 32 || source.size() != (overdrive ? 3368u : 3431u)) return;
    const auto crc = crc32(0, reinterpret_cast<const uint8_t*>(source.data()), static_cast<uInt>(source.size()));
    if (crc != (overdrive ? 0xf1dc18bcu : 0x21c92f77u)) return;

    const int direction = overdrive ? 1 : -1;
    for (const auto& s : kSurfaces) {
        auto& material = materials.list[s.index];
        material.friction += direction * s.friction;
        material.bounce += direction * s.bounce;
        material.ratio = overdrive ? s.hdRatio : s.xboxRatio;
        material.damage = overdrive ? 0.25f : s.xboxDamage;
    }
    for (const auto& p : kFriction) materials.friction[p.a][p.b] = materials.friction[p.b][p.a] = overdrive ? p.hd : p.xbox;
    for (const auto& p : kBounce) materials.bounce[p.a][p.b] = materials.bounce[p.b][p.a] = overdrive ? p.hd : p.xbox;
}

}  // namespace rerun::world
