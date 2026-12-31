#include "scene.h"

#include <cmath>
#include <numbers>
#include <vector>

#include "art.h"

namespace rerun::ui {
namespace {

using namespace art;

constexpr float kTurn = 2 * std::numbers::pi_v<float>;
constexpr float kHorizon = 530;

void mesa(Paint& p, float x, float ground, float w, float h, uint32_t seed, const Ink& ink, float edge) {
    const auto by = [&](uint32_t n, float most) { return (chance(seed, n) - 0.5f) * 2 * most; };
    const Vec shape[] = {{x - w * 0.62f, ground + 20}, {x - w * 0.46f, ground - h * 0.32f + by(1, 8)}, {x - w * 0.36f + by(2, 6), ground - h * 0.55f}, {x - w * 0.38f, ground - h * 0.9f}, {x - w * 0.2f, ground - h + by(3, 6)},
                         {x + w * 0.1f, ground - h * 0.96f + by(4, 8)}, {x + w * 0.36f, ground - h + by(5, 6)}, {x + w * 0.4f, ground - h * 0.6f}, {x + w * 0.5f + by(6, 6), ground - h * 0.3f}, {x + w * 0.66f, ground + 20}};
    shaded(p, shape, ink, {-w * 0.17f, 0}, edge);
    p.inside(shape, [&] {
        for (uint32_t i = 0; i < 4; i++) {
            const float at = x - w * 0.24f + w * 0.17f * static_cast<float>(i) + by(10 + i, 9);
            const Vec crack[] = {{at, ground - h * (0.93f - 0.1f * chance(seed, 20 + i))}, {at + by(30 + i, 6), ground - h * 0.6f}, {at + by(40 + i, 10), ground - h * (0.25f + 0.2f * chance(seed, 50 + i))}};
            p.line(curve(crack), edge * 0.8f, kBlack, false, true);
        }
    });
}

// Hot air above the ground: thin lines that wander
void heat(Paint& p, float W, float time) {
    for (uint32_t i = 0; i < 7; i++) {
        const float at = std::fmod(chance(5, i) * 1.3f + time * (0.006f + 0.004f * chance(6, i)), 1.3f) * W - 0.15f * W, y = kHorizon - 6 - 13 * static_cast<float>(i % 4), wide = 90 + 80 * chance(7, i);
        const float seen = 0.5f + 0.5f * std::sin(time * (0.5f + chance(8, i)) + 9 * chance(9, i));
        Vec way[9];
        for (int k = 0; k < 9; k++) {
            const float part = static_cast<float>(k) / 8;
            way[k] = {at + part * wide, y + 3.5f * std::sin(part * 9 + time * 2.6f + static_cast<float>(i))};
        }
        p.line(way, 4, rgb(0xfff3b0, 0.34f * seen), false, true);
    }
}

void birds(Paint& p, float W, float time) {
    for (uint32_t i = 0; i < 3; i++) {
        const float round = time * (0.22f + 0.03f * static_cast<float>(i)) + static_cast<float>(i) * 2.2f, flap = std::sin(time * 5 + static_cast<float>(i) * 2) * (std::sin(time * 0.6f + static_cast<float>(i)) > 0.1f ? 1.0f : 0.15f);
        const Vec at{W * 0.52f + std::cos(round) * 92, 300 + std::sin(round) * 24 + 9 * static_cast<float>(i)};
        const float s = 0.8f + 0.25f * std::sin(round);
        const Vec wing[] = {at + Vec{-17 * s, -7 * s - 6 * s * flap}, at + Vec{-7 * s, -4 * s - 2 * flap}, at, at + Vec{7 * s, -4 * s - 2 * flap}, at + Vec{17 * s, -7 * s - 6 * s * flap}};
        p.line(curve(wing, 4), 4.2f * s, kBlack, false, true);
    }
}

// Every kApart seconds one crosses the sky, now and then with a loop
void flight(Paint& p, float W, float time) {
    constexpr float kApart = 17, kSpeed = 300;
    const float number = std::floor(time / kApart), since = time - number * kApart;
    const auto n = static_cast<uint32_t>(number);
    const bool loops = n % 3 == 1;
    const float low = 60 + 60 * chance(77, n), bend = 45 + 40 * chance(78, n), loop = 105, start = -160, loopAt = W * 0.47f - start, round = kTurn * loop;
    const auto place = [&](float far) -> Vec {
        const auto line = [&](float x) { return low + (loops ? 60 : 0) + bend * (x / W - 0.35f) * (x / W - 0.35f); };
        if (!loops || far < loopAt) return {start + far, line(start + far)};
        if (far < loopAt + round) {
            const float angle = (far - loopAt) / loop;
            return Vec{start + loopAt + std::sin(angle) * loop, line(start + loopAt) + (std::cos(angle) - 1) * loop * 0.62f};
        }
        return {start + far - round, line(start + far - round)};
    };
    const float now = since * kSpeed;
    std::vector<Puff> smoke;
    const int newest = static_cast<int>(now / 26);
    for (int i = std::max(0, newest - 34); i <= newest; i++) {
        const float from = static_cast<float>(i) * 26, age = (now - from) / kSpeed, size = (9 + 21 * std::min(1.0f, age / 1.1f) + 5 * chance(n + 3, static_cast<uint32_t>(i))) * (1 - eased((age - 1.0f) / 1.9f));
        const Vec at = place(from - 62);
        if (size > 1.5f) smoke.push_back({at.x, at.y - age * 5 + 6 * (chance(n, static_cast<uint32_t>(i)) - 0.5f), size});
    }
    if (!smoke.empty()) cloud(p, smoke, 4);
    const Vec at = place(now), next = place(now + 4);
    if (at.x > W + 200) return;
    const auto keep = p.with(Transform::move(at.x, at.y) * Transform::turn(std::atan2(next.y - at.y, next.x - at.x) / kTurn * 360 + 2.5f * std::sin(time * 21)) * Transform::scale(0.72f, 0.72f));
    const float flame = 34 + 9 * std::sin(time * 47);
    const Vec fire[] = {{-68, -13}, {-68 - flame * 0.6f, -10}, {-74 - flame, 0}, {-68 - flame * 0.6f, 10}, {-68, 13}};
    solid(p, fire, rgb(0xff8a00), 4);
    rocket(p);
}

constexpr float kRolls = 650;  // where on the ground it comes by: behind the large cacti, in front of the small ones
void tumbleweed(Paint& p, float W, float time) {
    constexpr float kApart = 26, kSpeed = 170, kRadius = 27;
    const float since = std::fmod(time + 18, kApart), x = W + 80 - since * kSpeed;
    if (x < -90) return;
    const float hop = since * 3.1f, high = std::abs(std::sin(hop)) * (17 + 15 * std::sin(since * 0.9f)), ground = kRolls;
    p.fill(ellipse({x + 6, ground + 2}, kRadius * (1.05f - high / 140), 6, 20), kBlack.faded(0.33f));
    const float squash = 1 - 0.16f * std::max(0.0f, 1 - high / 8);
    const auto keep = p.with(Transform::move(x, ground - kRadius * squash - high) * Transform::scale(2 - squash, squash) * Transform::turn(-since * kSpeed / kRadius * 57.3f * 0.8f));
    p.fillCircle({0, 0}, kRadius - 1, rgb(0x8f5c2c, 0.5f));
    for (uint32_t i = 0; i < 9; i++) {
        Vec way[6];
        for (uint32_t k = 0; k < 6; k++) {
            const float angle = kTurn * (static_cast<float>(i) / 9 + static_cast<float>(k) * 0.13f), far = kRadius * (k == 0 || k == 5 ? 1.0f : 0.35f + 0.62f * chance(i + 40, k));
            way[k] = Vec{std::cos(angle), std::sin(angle)} * far;
        }
        const Shape twig = curve(way, 4);
        p.line(twig, 5.4f, kBlack, false, true);
        p.line(twig, 2.4f, i % 2 ? rgb(0xd9a05a) : rgb(0xb0712f));
    }
}

}  // namespace

void drawScene(Paint& p, const Scene& scene) {
    const float W = scene.width, time = scene.calm ? 0 : scene.time;
    constexpr Colour sky[] = {rgb(0xe8671f), rgb(0xf0822a), rgb(0xf69d38), rgb(0xfbb84c), rgb(0xffd166)};
    const Vec sun{W * 0.6f - scene.camera * 0.03f, 500};
    p.fill(box(0, 0, W, 800), sky[0]);
    for (int i = 1; i < 5; i++) p.fill(ellipse(sun, W * 0.86f - static_cast<float>(i) * W * 0.155f, W * 0.86f - static_cast<float>(i) * W * 0.155f, 90), sky[i]);
    rays(p, sun, W * 1.4f, 18, 5 + time * 0.8f, rgb(0xfff0a0, 0.17f));
    p.fill(ellipse(sun, 98, 98, 80), kBlack), p.fill(ellipse(sun, 93, 93, 80), rgb(0xfff3b0));
    if (!scene.calm) birds(p, W, time);
    {
        const auto keep = p.with(Transform::move(-scene.camera * 0.09f, 0));
        mesa(p, W * 0.47f, 540, 210, 190, 3, {rgb(0xc25a2a), rgb(0x9b3f22)}, 4);
        mesa(p, W * 0.95f, 540, 330, 250, 4, {rgb(0xc25a2a), rgb(0x9b3f22)}, 4);
    }
    {
        const auto keep = p.with(Transform::move(-scene.camera * 0.16f, 0));
        mesa(p, W * 0.05f, 560, 420, 200, 8, {rgb(0xa94b27), rgb(0x7d321f)}, 5);
        mesa(p, W * 1.2f, 556, 380, 170, 9, {rgb(0xa94b27), rgb(0x7d321f)}, 5);
    }
    if (!scene.calm) heat(p, W, time);
    // The ground and the road that comes to us: going to the side turns it about the horizon
    const float lean = -scene.camera / 270;
    {
        const auto keep = p.with(Transform::move(0, kHorizon) * Transform::lean(lean, 0) * Transform::move(0, -kHorizon));
        const Vec land[] = {{-700, 536}, {-20, 540}, {W * 0.2f, 526}, {W * 0.45f, 538}, {W * 0.7f, 524}, {W + 20, 536}, {W + 700, 530}};
        Shape ground = curve(land);
        ground.push_back({W + 700, 830}), ground.push_back({-700, 830});
        solid(p, ground, rgb(0xd99a4a));
        p.inside(ground, [&] {
            const Vec dark[] = {{-700, 640}, {-300, 590}, {-20, 600}, {W * 0.25f, 640}, {W * 0.3f, 830}, {-700, 830}}, right[] = {{W * 0.86f, 830}, {W * 0.9f, 660}, {W * 1.1f, 610}, {W + 700, 650}, {W + 700, 830}};
            p.fill(curve(dark), rgb(0xb9762f)), p.fill(curve(right), rgb(0xc98638));
            const Vec road[] = {{W * 0.565f, 520}, {W * 0.58f, 520}, {W * 0.6f, 580}, {W * 0.62f, 680}, {W * 0.72f, 820}, {W * 0.14f, 820}, {W * 0.4f, 680}, {W * 0.545f, 590}};
            solid(p, road, rgb(0x57505c), 6);
            const Vec dashes[][4] = {{{W * 0.565f, 552}, {W * 0.572f, 552}, {W * 0.57f, 584}, {W * 0.56f, 584}}, {{W * 0.553f, 606}, {W * 0.568f, 606}, {W * 0.55f, 660}, {W * 0.526f, 660}}, {{W * 0.508f, 690}, {W * 0.54f, 690}, {W * 0.49f, 800}, {W * 0.43f, 800}}};
            for (const auto& d : dashes) p.fill(d, kYellow);
        });
    }
    // In the air, far behind everything that stands on the ground
    if (scene.calm) {
        // As if somebody had stopped the film
        const auto keep = p.with(Transform::move(-scene.camera * 0.05f, 0));
        Puff trail[9];
        for (int i = 0; i < 9; i++) {
            const float t = static_cast<float>(i) / 8;
            trail[i] = {W * 0.66f - t * W * 0.12f, 66 + t * t * 52 + 7 * std::sin(t * 17), 14 + t * 16 + 5 * std::sin(t * 23)};
        }
        cloud(p, trail, 4);
        const auto turned = p.with(Transform::move(W * 0.7f, 58) * Transform::turn(-9) * Transform::scale(0.72f, 0.72f));
        rocket(p);
    } else flight(p, W, time + 14);
    // On the ground, the farthest first: the higher its foot in the picture, the farther away
    struct Cactus {
        float x, y, size;
        uint32_t kind;
        float foot() const { return y + 58 * size; }
    };
    const Cactus cacti[] = {{W * 0.665f, 540, 0.42f, 1}, {W * 0.41f, 545, 0.55f, 0}, {W * 0.055f, 610, 1.25f, 1}, {W + 200, 625, 1.3f, 2}};
    auto rolls = [&, done = scene.calm](float until) mutable {
        if (done || until < kRolls) return;
        done = true;
        const auto keep = p.with(Transform::move(lean * (kRolls - kHorizon), 0));
        tumbleweed(p, W, time);
    };
    for (const Cactus& one : cacti) {
        rolls(one.foot());
        const auto keep = p.with(Transform::move(one.x + lean * (one.foot() - kHorizon), one.y) * Transform::scale(one.size, one.size));
        p.fill(ellipse({30, 60}, 62, 9), kBlack.faded(0.35f));
        cactus(p, one.kind);
    }
}

void dust(Paint& p, Vec at, float width, float age) {
    if (age < 0 || age > 0.7f) return;
    std::vector<Puff> puffs;
    const float part = age / 0.7f, size = (12 + 26 * std::sqrt(part)) * (1 - eased((part - 0.35f) / 0.65f));
    if (size < 2) return;
    for (uint32_t i = 0; i < 11; i++) {
        const float to = (static_cast<float>(i) - 5) / 5;
        puffs.push_back({at.x + to * (width * 0.5f + 70 * std::sqrt(part)), at.y - 14 * part * (1 - std::abs(to)) - 5 * chance(3, i), size * (0.7f + 0.5f * chance(4, i))});
    }
    cloud(p, puffs, 4, {rgb(0xf0d3a0), rgb(0xc99a5c)});
}

}  // namespace rerun::ui
