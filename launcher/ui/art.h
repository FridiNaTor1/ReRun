#pragma once
// The launcher's own drawings: everything that has a thick outline and one step of shade.
#include <span>
#include <string_view>

#include "paint.h"

namespace rerun::ui::art {

struct Ink {
    Colour light, dark;
};
inline constexpr Colour kBlack = rgb(0x0b0a0d), kWhite = rgb(0xfffdf5), kYellow = rgb(0xffdc0a), kPaper = rgb(0xf6ecd0);
inline constexpr Ink kMetal{rgb(0x9a97a6), rgb(0x73707f)}, kDarkMetal{rgb(0x6d6979), rgb(0x55515f)}, kWood{rgb(0xc98a43), rgb(0x96602a)}, kDarkWood{rgb(0x8f5c2c), rgb(0x67401c)},
    kGold{rgb(0xffdc0a), rgb(0xe59a00)}, kRed{rgb(0xd62a2a), rgb(0x8f1420)}, kPink{rgb(0xee1c52), rgb(0xa40c38)}, kSmoke{rgb(0xffffff), rgb(0xc3c1cc)}, kGreen{rgb(0x36b83a), rgb(0x1d7a2c)},
    kRubber{rgb(0x33313a), rgb(0x1a191f)}, kCopper{rgb(0xd07a35), rgb(0x93501d)}, kCactus{rgb(0x5a9a3c), rgb(0x356b2c)};
inline constexpr float kEdge = 5;

void solid(Paint& paint, std::span<const Vec> shape, Colour fill, float edge = kEdge);
// The dark step stays where the shape pushed by `by` does not reach
void shaded(Paint& paint, std::span<const Vec> shape, const Ink& ink, Vec by, float edge = kEdge);
void hardShadow(Paint& paint, std::span<const Vec> shape, Vec by, float dark = 0.45f);

void bolt(Paint& paint, Vec at, float radius, float turned, const Ink& ink = kMetal, float edge = 3);
void nut(Paint& paint, Vec at, float radius, float turned, const Ink& ink = kMetal, float edge = 4);
// A sheet of metal, its corners a little off, with a bolt in each
Shape plate(Paint& paint, float x, float y, float width, float height, uint32_t seed, const Ink& ink = kMetal, float bolts = 8);
// A board, broken at one end; `points`: the other one is an arrow
Shape plankShape(float x, float y, float width, float height, uint32_t seed, bool points = false);
Shape plank(Paint& paint, float x, float y, float width, float height, uint32_t seed, const Ink& ink = kWood, bool points = false);
void girder(Paint& paint, std::span<const Vec> way, float width, const Ink& ink = kDarkMetal);
void chain(Paint& paint, Vec from, Vec to, float size);

struct Puff {
    float x, y, radius;
};
void cloud(Paint& paint, std::span<const Puff> puffs, float edge = kEdge, const Ink& ink = kSmoke);
void burst(Paint& paint, Vec at, float radius, int points, float turned, uint32_t seed, const Ink& ink = kGold, float edge = kEdge);

// In units of their own, about 100 high, the middle at 0, 0; they look to the right
void glove(Paint& paint, const Ink& ink = kRed);
void spring(Paint& paint, Vec from, Vec to, float width, int turns, float edge = 3.5f);
void wheel(Paint& paint, float turned);
void rocket(Paint& paint, const Ink& nose = kPink);
void disc(Paint& paint, float turned, const Ink& ink = kMetal);
void wrench(Paint& paint, const Ink& ink = kMetal);
void cactus(Paint& paint, uint32_t kind);

// Dots in rows, larger from `from` (0) to `to` (1)
void halftone(Paint& paint, float x, float y, float width, float height, float apart, Vec from, Vec to, Colour colour);
void rays(Paint& paint, Vec from, float reach, int count, float turned, Colour colour);

}  // namespace rerun::ui::art
