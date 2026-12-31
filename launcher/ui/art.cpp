#include "art.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rerun::ui::art {
namespace {

constexpr float kTurn = 2 * std::numbers::pi_v<float>;

Shape moved(std::span<const Vec> shape, Vec by) {
    Shape out(shape.begin(), shape.end());
    for (Vec& p : out) p = p + by;
    return out;
}

}  // namespace

void solid(Paint& paint, std::span<const Vec> shape, Colour fill, float edge) {
    if (edge > 0) paint.line(shape, edge * 2, kBlack, true);
    paint.fill(shape, fill);
}

void shaded(Paint& paint, std::span<const Vec> shape, const Ink& ink, Vec by, float edge) {
    solid(paint, shape, ink.dark, edge);
    paint.inside(shape, [&] { paint.fill(moved(shape, by), ink.light); });
}

void hardShadow(Paint& paint, std::span<const Vec> shape, Vec by, float dark) {
    paint.fill(moved(shape, by), kBlack.faded(dark));
}

void bolt(Paint& paint, Vec at, float radius, float turned, const Ink& ink, float edge) {
    paint.fillCircle(at, radius + edge, kBlack);
    paint.fillCircle(at, radius, ink.dark);
    paint.fillCircle(at + Vec{-radius * 0.12f, -radius * 0.14f}, radius * 0.8f, ink.light);
    const auto keep = paint.with(Transform::move(at.x, at.y) * Transform::turn(turned));
    paint.fill(box(-radius * 0.72f, -radius * 0.14f, radius * 1.44f, radius * 0.28f), kBlack);
}

void nut(Paint& paint, Vec at, float radius, float turned, const Ink& ink, float edge) {
    Shape six;
    for (int i = 0; i < 6; i++) {
        const float angle = kTurn * (static_cast<float>(i) / 6 + turned / 360);
        six.push_back(at + Vec{std::cos(angle), std::sin(angle)} * radius);
    }
    shaded(paint, six, ink, {-radius * 0.18f, -radius * 0.2f}, edge);
    paint.fillCircle(at, radius * 0.5f, kBlack);
    paint.fillCircle(at + Vec{radius * 0.05f, radius * 0.06f}, radius * 0.36f, ink.dark);
}

Shape plate(Paint& paint, float x, float y, float width, float height, uint32_t seed, const Ink& ink, float bolts) {
    const Shape shape = rough(box(x, y, width, height), std::min(7.0f, height * 0.08f), seed);
    solid(paint, shape, ink.dark);
    paint.inside(shape, [&] {
        paint.fill(moved(shape, {-4, -7}), ink.light);
        // Where the light falls on it
        const float at = x + width * (0.15f + 0.5f * chance(seed, 40));
        paint.fill(Shape{{at, y - 9}, {at + 26, y - 9}, {at + 26 - height * 0.5f, y + height + 9}, {at - height * 0.5f, y + height + 9}}, kWhite.faded(0.13f));
        paint.fill(Shape{{at + 38, y - 9}, {at + 46, y - 9}, {at + 46 - height * 0.5f, y + height + 9}, {at + 38 - height * 0.5f, y + height + 9}}, kWhite.faded(0.13f));
    });
    if (bolts > 0) {
        const float in = bolts * 2;
        const Vec toward[] = {{in, in}, {-in, in}, {-in, -in}, {in, -in}};
        for (uint32_t i = 0; i < 4; i++) bolt(paint, shape[i] + toward[i], bolts, chance(seed, 50 + i) * 180, ink, 2.6f);
    }
    return shape;
}

Shape plankShape(float x, float y, float width, float height, uint32_t seed, bool points) {
    const float off = height * 0.09f;
    const auto by = [&](uint32_t number, float most) { return (chance(seed, number) - 0.5f) * 2 * most; };
    Shape shape{{x + by(0, off), y + by(1, off)}, {x + width * 0.45f, y + by(2, off * 0.5f)}, {x + width - (points ? height * 0.42f : 0) + by(3, off), y + by(4, off)}};
    if (points) shape.push_back({x + width + height * 0.12f, y + height / 2 + by(5, off)});
    shape.push_back({x + width - (points ? height * 0.42f : 0) + by(6, off), y + height + by(7, off)});
    shape.push_back({x + width * 0.55f, y + height + by(8, off * 0.5f)});
    shape.push_back({x + by(9, off), y + height + by(10, off)});
    // Broken: splinters
    shape.push_back({x + height * 0.26f, y + height * 0.74f});
    shape.push_back({x - height * 0.05f + by(11, off), y + height * 0.62f});
    shape.push_back({x + height * 0.2f, y + height * 0.4f});
    shape.push_back({x - height * 0.12f + by(12, off), y + height * 0.24f});
    return shape;
}

Shape plank(Paint& paint, float x, float y, float width, float height, uint32_t seed, const Ink& ink, bool points) {
    const auto by = [&](uint32_t number, float most) { return (chance(seed, number) - 0.5f) * 2 * most; };
    const Shape shape = plankShape(x, y, width, height, seed, points);
    solid(paint, shape, ink.dark);
    paint.inside(shape, [&] {
        paint.fill(moved(shape, {-3, -height * 0.11f}), ink.light);
        for (uint32_t i = 0; i < 6; i++) {  // the grain
            const float from = x + width * (chance(seed, 20 + i) * 0.85f), far = width * (0.1f + 0.22f * chance(seed, 30 + i)), at = y + height * (0.14f + 0.13f * static_cast<float>(i));
            const Vec way[] = {{from, at}, {from + far * 0.4f, at + by(40 + i, 3)}, {from + far, at + by(50 + i, 4)}};
            paint.line(curve(way), 3.4f, ink.dark, false, true);
        }
    });
    return shape;
}

void girder(Paint& paint, std::span<const Vec> way, float width, const Ink& ink) {
    paint.line(way, width + 9, kBlack);
    paint.line(way, width, ink.dark);
    const Shape higher = moved(way, {0, -width * 0.1f});
    paint.line(higher, width * 0.8f, ink.light);
    for (size_t i = 0; i < way.size(); i++) bolt(paint, way[i], width * 0.2f, 40 * static_cast<float>(i), ink, 2.4f);
    for (size_t i = 0; i + 1 < way.size(); i++)
        if (std::hypot(way[i + 1].x - way[i].x, way[i + 1].y - way[i].y) > width * 4.5f) bolt(paint, (way[i] + way[i + 1]) * 0.5f, width * 0.2f, 25 + 60 * static_cast<float>(i), ink, 2.4f);
}

void chain(Paint& paint, Vec from, Vec to, float size) {
    const Vec way = to - from;
    const float far = std::hypot(way.x, way.y);
    const int links = std::max(1, static_cast<int>(far / (size * 1.25f)));
    const auto keep = paint.with(Transform::move(from.x, from.y) * Transform::turn(std::atan2(way.y, way.x) / kTurn * 360));
    for (int i = 0; i < links; i++) {
        const float middle = far * (static_cast<float>(i) + 0.5f) / static_cast<float>(links);
        const Shape link = i % 2 ? ellipse({middle, 0}, size * 0.85f, size * 0.12f, 14) : ellipse({middle, 0}, size * 0.8f, size * 0.42f, 18);
        paint.line(link, size * 0.55f, kBlack, true);
        paint.line(link, size * 0.22f, kMetal.light, true);
    }
}

void cloud(Paint& paint, std::span<const Puff> puffs, float edge, const Ink& ink) {
    for (const Puff& p : puffs) paint.fillCircle({p.x, p.y}, p.radius + std::min(edge, p.radius * 0.3f), kBlack);
    for (const Puff& p : puffs) paint.fillCircle({p.x, p.y}, p.radius, ink.light);
    // Each has its shade below on the right, and what stands before it covers that
    for (const Puff& p : puffs) {
        const Shape round = ellipse({p.x, p.y}, p.radius, p.radius, 48);
        paint.inside(round, [&] {
            paint.fill(round, ink.dark);
            paint.fillCircle({p.x - p.radius * 0.13f, p.y - p.radius * 0.16f}, p.radius * 0.98f, ink.light);
        });
    }
    // A few strokes where two of them meet
    for (size_t i = 0; i + 1 < puffs.size(); i += 2) {
        const Puff& p = puffs[i];
        Shape stroke;
        const float start = kTurn * (0.02f + 0.13f * static_cast<float>(i % 3));
        for (int k = 0; k <= 8; k++) stroke.push_back(Vec{p.x, p.y} + Vec{std::cos(start + static_cast<float>(k) * 0.11f), std::sin(start + static_cast<float>(k) * 0.11f)} * (p.radius * 0.99f));
        paint.line(stroke, edge * 0.8f, kBlack, false, true);
    }
}

void burst(Paint& paint, Vec at, float radius, int points, float turned, uint32_t seed, const Ink& ink, float edge) {
    const Shape outer = star(at, radius, radius * 0.55f, points, turned, 0.32f, seed);
    solid(paint, outer, ink.dark, edge);
    paint.inside(outer, [&] {
        paint.fill(star(at, radius * 0.84f, radius * 0.45f, points, turned, 0.32f, seed), ink.light);
        paint.fill(star(at, radius * 0.4f, radius * 0.2f, points, turned, 0.32f, seed), kWhite.faded(0.85f));
    });
}

void glove(Paint& paint, const Ink& ink) {
    // The cuff, then the fist with its thumb over it
    const Shape cuff = rough(Shape{{-62, -27}, {-34, -31}, {-32, 29}, {-60, 27}}, 2, 5);
    shaded(paint, cuff, ink, {-2, -9});
    const Vec fist[] = {{-38, -34}, {-16, -50}, {16, -53}, {44, -42}, {56, -12}, {52, 22}, {34, 44}, {4, 48}, {-24, 40}, {-40, 24}};
    const Shape round = smooth(fist, 6);
    shaded(paint, round, ink, {-6, -13});
    paint.inside(round, [&] {
        const Vec shine[] = {{-14, -38}, {8, -44}, {30, -36}, {22, -30}, {2, -34}};
        paint.fill(smooth(shine, 5), kWhite.faded(0.45f));
    });
    const Vec thumb[] = {{-24, 6}, {-4, -8}, {18, -4}, {28, 10}, {16, 24}, {-8, 24}};
    const Shape over = smooth(thumb, 6);
    shaded(paint, over, ink, {-3, -8}, 4);
    const Vec fold[] = {{54, -8}, {42, -2}, {36, 10}};
    paint.line(curve(fold), 4.5f, kBlack, false, true);
}

void spring(Paint& paint, Vec from, Vec to, float width, int turns, float edge) {
    const Vec way = to - from;
    const float far = std::hypot(way.x, way.y);
    if (far < 1) return;
    const Vec ahead = way * (1 / far), side{-ahead.y, ahead.x};
    Shape zigzag;
    for (int i = 0; i <= turns * 2; i++) zigzag.push_back(from + way * (static_cast<float>(i) / static_cast<float>(turns * 2)) + side * (i % 2 ? width / 2 : -width / 2));
    paint.line(zigzag, 7 + edge * 2, kBlack);
    paint.line(zigzag, 7, kMetal.light);
    // What lies behind is darker
    for (size_t i = 1; i + 1 < zigzag.size(); i += 2) {
        const Vec back[] = {zigzag[i], zigzag[i + 1]};
        paint.line(back, 7, kMetal.dark);
    }
}

void wheel(Paint& paint, float turned) {
    const Shape side = ellipse({-16, 5}, 42, 50);
    solid(paint, side, kRubber.dark);
    const Shape front = ellipse({0, 0}, 42, 50);
    for (int i = 0; i < 9; i++) {  // the tread between the two
        const float angle = kTurn * (static_cast<float>(i) / 18 + turned / 360);
        const Vec p{std::cos(angle) * 42, std::sin(angle) * 50};
        const Vec tread[] = {p, p + Vec{-16, 5}};
        paint.line(tread, 5, kBlack);
    }
    shaded(paint, front, kRubber, {-3, -5}, 3);
    const Shape rim = ellipse({3, 0}, 20, 25);
    shaded(paint, rim, kCopper, {-3, -4}, 4);
    for (int i = 0; i < 5; i++) {
        const float angle = kTurn * (static_cast<float>(i) / 5 + turned / 360);
        paint.fillCircle({3 + std::cos(angle) * 12.5f, std::sin(angle) * 16}, 3, kBlack);
    }
    paint.fillCircle({3, 0}, 5.5f, kBlack);
}

void rocket(Paint& paint, const Ink& nose) {
    const Vec up[] = {{-50, -16}, {-78, -46}, {-84, -40}, {-70, -8}}, down[] = {{-50, 16}, {-78, 46}, {-84, 40}, {-70, 8}};
    shaded(paint, down, nose, {-2, -8});
    shaded(paint, up, nose, {-2, -8});
    const Vec body[] = {{-70, -13}, {-30, -28}, {20, -30}, {58, -18}, {88, 0}, {58, 18}, {20, 30}, {-30, 28}, {-70, 13}};
    const Shape round = smooth(body, 5);
    shaded(paint, round, kSmoke, {-2, -13});
    paint.inside(round, [&] {
        const Vec tip[] = {{30, -40}, {44, 0}, {30, 40}, {110, 40}, {110, -40}};
        paint.fill(curve(tip, 1), nose.dark);
        paint.fill(moved(tip, {-1, -14}), nose.light);
        const Vec seam[] = {{30, -32}, {41, 0}, {30, 32}};
        paint.line(curve(seam), 4.5f, kBlack);
        const Vec shine[] = {{54, -14}, {74, -5}, {56, -7}};
        paint.fill(shine, kWhite);
    });
    paint.line(round, 4, kBlack, true);
    const Vec fin[] = {{-72, 0}, {-40, -4}, {-30, 0}, {-40, 4}};
    shaded(paint, fin, nose, {0, -3}, 4);
}

void disc(Paint& paint, float turned, const Ink& ink) {
    const Shape round = ellipse({0, 0}, 50, 50, 56);
    solid(paint, round, ink.light);
    paint.inside(round, [&] {
        const auto keep = paint.with(Transform::turn(turned));
        const Vec one[] = {{0, 0}, {70, -34}, {70, -6}}, two[] = {{0, 0}, {-70, 34}, {-70, 6}}, three[] = {{0, 0}, {70, 2}, {70, 12}}, four[] = {{0, 0}, {-70, -2}, {-70, -12}};
        paint.fill(one, kWhite), paint.fill(two, kWhite), paint.fill(three, ink.dark), paint.fill(four, ink.dark);
    });
    paint.fillCircle({0, 0}, 18, kBlack), paint.fillCircle({0, 0}, 14, ink.dark), paint.fillCircle({0, 0}, 9, kBlack), paint.fillCircle({0, 0}, 6, kPaper);
}

void wrench(Paint& paint, const Ink& ink) {
    const Vec tool[] = {{-50, -9}, {18, -9}, {26, -22}, {42, -26}, {56, -20}, {40, -11}, {40, 7}, {57, 15}, {42, 24}, {26, 20}, {18, 9}, {-50, 9}, {-58, 0}};
    shaded(paint, tool, ink, {-1, -6}, 4.5f);
    paint.fillCircle({-46, 0}, 4, kBlack);
}

void cactus(Paint& paint, uint32_t kind) {
    const auto arm = [&](std::initializer_list<Vec> way, float width) {
        const Shape line = curve(std::vector<Vec>(way), 6);
        paint.line(line, width + 10, kBlack);
        paint.line(line, width, kCactus.dark);
        paint.line(moved(line, {-width * 0.1f, -1}), width * 0.72f, kCactus.light);
    };
    if (kind % 2) arm({{0, 12}, {28, 10}, {34, -8}, {34, -26}}, 15);
    arm({{0, 26}, {-26, 24}, {-32, 6}, {-32, -14}}, 15);
    arm({{0, 58}, {-2, 0}, {1, -50}}, 25);
    const float at[] = {-34, -12, 8, 32};
    for (const float y : at) {
        const Vec prick[] = {{-4, y}, {3, y + 7}};
        paint.line(prick, 3, kBlack);
    }
}

void halftone(Paint& paint, float x, float y, float width, float height, float apart, Vec from, Vec to, Colour colour) {
    const Vec way = to - from;
    const float far = way.x * way.x + way.y * way.y;
    int row = 0;
    for (float py = y; py < y + height + apart; py += apart * 0.5f, row++)
        for (float px = x + (row % 2 ? apart * 0.5f : 0); px < x + width + apart; px += apart) {
            const Vec p = Vec{px, py} - from;
            const float part = std::clamp((p.x * way.x + p.y * way.y) / far, 0.0f, 1.0f);
            const float radius = apart * 0.46f * std::sqrt(part);
            if (radius > apart * 0.06f) paint.fillCircle({px, py}, radius, colour);
        }
}

void rays(Paint& paint, Vec from, float reach, int count, float turned, Colour colour) {
    for (int i = 0; i < count; i++) {
        const float a = kTurn * (static_cast<float>(i) / static_cast<float>(count) + turned / 360), b = a + kTurn / static_cast<float>(count * 2);
        const Vec ray[] = {from, from + Vec{std::cos(a), std::sin(a)} * reach, from + Vec{std::cos(b), std::sin(b)} * reach};
        paint.fill(ray, colour);
    }
}

}  // namespace rerun::ui::art
