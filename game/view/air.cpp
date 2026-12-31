#include "view/air.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "sim_rate.h"
#include "world/noise.h"
#include "world/random.h"

namespace rerun::view {

bool lineShows(const world::SeenSpeedLine& line, const Vec3& eye) {
    const Vec3 out = Vec3(line.out) - Vec3(line.at), toEye = eye - Vec3(line.at);
    return length(out) * length(toEye) * 0.675f > std::abs(dot(out, toEye));
}

uint32_t lineColour(const world::SeenSpeedLine& line) { return static_cast<uint32_t>(std::nearbyint(static_cast<float>(line.steps) * 0.125f * 128)) << 24; }

std::array<Vec3, kLinePoints> linePoints(const world::SeenSpeedLine& line) {
    constexpr float kTimes[kLinePoints] = {1.25f, 1, 0.75f, 0.5f, 0.25f};  // 0: where it is now, 1: two steps ago
    const Vec3 now = line.way[0], one = Vec3(line.way[1]) - now, two = Vec3(line.way[2]) - now;
    const float whole = std::max(length(two), 96.0f / kStepsPerSecond);
    const Vec3 b = (one * 4.0f - two) * (1 / whole), a = (two * 2.0f - one * 4.0f) * (1 / whole);
    std::array<Vec3, kLinePoints> out;
    for (size_t i = 0; i < kLinePoints; i++) out[i] = now + b * kTimes[i] + a * (kTimes[i] * kTimes[i]);
    return out;
}

std::optional<FumeLines> fumeLines(const world::SeenFume& fume, const Camera& camera) {
    const Vec3 &eye = camera.place.position, &right = camera.place.axis[0], &up = camera.place.axis[1], &ahead = camera.place.axis[2];
    const Vec3 away = Vec3(fume.place) - eye, head = fume.head;
    if (!(dot(away, away) < 16384.0f)) return {};
    const float far = dot(head - eye, ahead), left = fume.left / 0.375f;
    const float start = (1 - left) * far * 0.065f + 0.3f;
    FumeLines out;
    out.colour = static_cast<uint32_t>(std::nearbyint(std::clamp(left, 0.0f, 1.0f) * 255)) << 24;
    out.width = (0.01f - left * 0.005f) * far;
    constexpr float kAngles[4] = {-0.5f, -0.25f, 0.25f, 0.5f};
    for (size_t i = 0; i < 4; i++) {
        const Vec3 way = up * std::cos(kAngles[i]) - right * std::sin(kAngles[i]), from = head + way * start;
        out.lines[i] = {from, from + way * (far * 0.05f), from + way * (far * 0.07f)};
    }
    return out;
}

std::array<SuctionLine, 8> suctionLines(const world::SeenSuction& seen, float time, float step) {
    std::array<SuctionLine, 8> out;
    for (size_t i = 0; i < out.size(); i++) {
        const double turns = static_cast<double>(static_cast<float>(i)) * 0.6f + static_cast<double>(time) * 4;
        const float part = static_cast<float>(turns - std::nearbyint(turns - 0.5));
        out[i].colour = static_cast<uint32_t>(std::nearbyint((1 - part * 0.875f) * 255)) << 24;
        const float angle = (static_cast<float>(i) - 3.5f) * 0.125f;
        // From 8 m out to the mouth; 0x99050
        const auto curve = [angle](const world::SeenSuction::Mouth& mouth, float moved) {
            const Vec3 at = mouth.at, ahead = mouth.ahead, across = mouth.across;
            const Vec3 near = at + ahead * 3.0f, far = at + (ahead * std::cos(angle) + across * std::sin(angle)) * 8.0f;
            std::array<Vec3, kLinePoints> points;
            for (size_t k = 0; k < kLinePoints; k++) {
                const float s = static_cast<float>(kLinePoints - k) * 0.1f + moved * 0.5f, u = 1 - s;
                points[k] = far * (u * u) + near * (2 * u * s) + at * (s * s);
            }
            return points;
        };
        out[i].now = curve(seen.now, part);
        out[i].before = curve(seen.before, part - step * 4);
    }
    return out;
}

std::array<SawLine, 6> sawLines(const world::SeenSaw& seen, const Vec3& eye, float time, float step) {
    constexpr float kLong[3] = {1, 0.75f, 1.25f};  // 0x27b564
    std::array<SawLine, 6> out;
    for (size_t i = 0; i < out.size(); i++) {
        const size_t line = i / 2;
        const bool other = i & 1;
        const double turns = (static_cast<double>(other) * 0.25 + time) * 3;
        const float part = static_cast<float>((turns - std::nearbyint(turns) + 0.5 + static_cast<double>(line)) * 0.33333334f);
        out[i].colour = static_cast<uint32_t>(std::nearbyint((1 - part * 0.875f) * 255)) << 24;
        const auto beside = [&](const world::SeenSaw::Blade& blade, float moved) {
            const Vec3 at = blade.at, way = blade.way;
            const Vec3 middle = at + normalized(cross(way, at - eye)) * ((moved + 1) * (other ? -0.25f : 0.25f)), half = way * ((1.25f - moved * 0.5f) * kLong[line]);
            return std::array{middle - half, middle, middle + half};
        };
        out[i].now = beside(seen.now, part);
        out[i].before = beside(seen.before, part - step);
    }
    return out;
}

std::optional<std::array<Edge, 2>> rodEdges(const Vec3& from, const Vec3& to, const Vec3& eye, float width) {
    Vec3 side = cross(to - from, from - eye);
    const float size = length(side);
    if (size < 0.03125f) return {};
    side = side * (width / size);
    return std::array{Edge{AirCorner{from + side, 0.5f, 1}, AirCorner{from - side, 0.5f, 0}}, Edge{AirCorner{to + side, 0.5f, 1}, AirCorner{to - side, 0.5f, 0}}};
}

RingEdges ringEdges(const world::SeenRing& ring) {
    const float left = 1 - ring.part, half = ring.since * 0.5f;
    physics::Q4 turn = physics::along(ring.speed);
    physics::turnAbout(turn, 0, (ring.part + ring.part + (half - std::nearbyint(half)) * 4) * std::numbers::pi_v<float>);
    const physics::AxesPlace place{ring.at, physics::axesOf(turn)};
    const float inner = ring.part * 1.75f + 0.25f;
    const float radius[2] = {inner, (left * left * 0.25f + 2 * ring.part * left * 0.5f + 1) * inner};
    RingEdges out;
    for (int i = 0; i < 32; i++) {
        const float angle = static_cast<float>(i) * 0.20943952f, r = radius[i & 1];
        out[static_cast<size_t>(i / 2)][static_cast<size_t>(i & 1)] = {Vec3(physics::point(place, {0, std::sin(angle) * r, std::cos(angle) * 1.5f * r})),
                                                                       static_cast<float>(i) * 0.53333336f, static_cast<float>(i & 1)};
    }
    return out;
}

WhirlBands whirlBands(const Bend& bend, float time, float now) {
    WhirlBands out;
    for (size_t band = 0; band < out.size(); band++) {
        const double k = static_cast<double>(band) * 0.125;
        const double along = (std::sin((3 - k * 1.5) * time) * 0.046875 + k) * 80;
        const auto y = static_cast<float>(std::sin(k * 6351.5) * 2.5), z = static_cast<float>(std::cos(k * 6351.5) * 2.5);
        std::array<Vec3, 2> middle, toY, toZ;  // of its low and its high edge
        for (size_t e = 0; e < 2; e++) {
            const double t = k + 0.25 * static_cast<double>(e), u = 1 - t;
            const auto r = static_cast<float>(t * t * 24 + u * u * 6 + t * u * 10), x = static_cast<float>(along + 20 * static_cast<double>(e));
            middle[e] = bentPlace(bend, {x, y, z});
            toY[e] = bentPlace(bend, {x, y + r, z}) - middle[e], toZ[e] = bentPlace(bend, {x, y, z + r}) - middle[e];
        }
        const double turns = (k * 0.875 - 1) * time - std::nearbyint((k * 0.875 - 1) * now);
        for (size_t i = 0; i < 16; i++) {
            const double angle = turns * 6.2831855 + static_cast<double>(i) * 0.44879895;
            const size_t e = i & 1;
            out[band][i / 2][e] = {middle[e] + toY[e] * static_cast<float>(std::sin(angle)) + toZ[e] * static_cast<float>(std::cos(angle)),
                                   static_cast<float>(turns - static_cast<double>(i) * 0.071428575), 2.0f * static_cast<float>(e)};
        }
    }
    return out;
}

RingEdges beamEdges(const world::SeenBeam& beam, const world::SeenBeam::Ring& ring) {
    constexpr float kPi = std::numbers::pi_v<float>, kLong = 26, kSways = 10;
    const float down = ring.part, left = 1 - down, half = ring.since * 0.5f;
    // Between the values that it has at the saucer, halfway and on the ground
    const auto between = [&](float top, float middle, float bottom) { return left * left * top + 2 * down * left * middle + down * down * bottom; };
    const float inner = between(0.5f, 4, 6) * static_cast<float>(std::sin(ring.since * 4.0) * 0.25 + 0.75), wider = between(0.25f, 0.325f, 0.325f), aside = between(0.125f, 4, 0);
    const float radius[2] = {inner, (wider + 1) * inner};
    const Vec3 way = Vec3(beam.up) * -kLong;
    const double around = static_cast<double>(ring.since) * (2 * kPi);  // late in a match a float is too rough for this
    const auto s = static_cast<float>(std::sin(around)), c = static_cast<float>(std::cos(around));
    physics::Q4 turn = physics::along({way[0] + c * kSways, way[1] + s * kSways, way[2]});
    physics::turnAbout(turn, 0, (down + down + (half - std::nearbyint(half)) * 4) * kPi);
    const Vec3 at = Vec3(beam.at) + way * down;
    const physics::AxesPlace place{{at[0] + s * aside, at[1] + c * aside, at[2]}, physics::axesOf(turn)};
    RingEdges out;
    for (int i = 0; i < 32; i++) {
        const float angle = static_cast<float>(i) * 0.20943952f, edge = static_cast<float>(i & 1), r = radius[i & 1];
        out[static_cast<size_t>(i / 2)][static_cast<size_t>(i & 1)] = {Vec3(physics::point(place, {edge * wider * 3, std::sin(angle) * r, std::cos(angle) * r})),
                                                                       static_cast<float>(i) * 0.26666668f, edge};
    }
    return out;
}

std::vector<GhostPoint> ghostPath(const pita::Mesh& mesh) {
    std::vector<GhostPoint> out;
    float at = 0;
    for (size_t i = 0; i + 1 < mesh.vertices.size(); i += 2) {
        const GhostPoint next{mesh.vertices[i].position, mesh.vertices[i + 1].position};
        if (!out.empty()) at += (length(next.left - out.back().left) + length(next.right - out.back().right)) * 0.5f;
        out.push_back(next);
        out.back().at = at;
    }
    for (GhostPoint& p : out) p.at /= std::max(at, 0.125f);
    if (!out.empty()) out.back().at = 1;
    return out;
}

std::array<Edge, 4> ghostStrip(std::span<const GhostPoint> path, const Vec3& place, float life, const Camera& camera) {
    const Transform& eye = camera.place;
    const Vec3 seen = place - eye.position;
    const float aside = life * 0.875f + 0.125f, ahead = (dot(eye.axis[2], seen) - 3) * life + 3;
    const Vec3 middle = eye.position + eye.axis[0] * (dot(eye.axis[0], seen) * aside) + eye.axis[1] * (dot(eye.axis[1], seen) * aside) + eye.axis[2] * ahead;
    const float turn = std::atan2(eye.axis[2][1], eye.axis[2][0]), c = std::cos(turn), s = std::sin(turn);
    const auto world = [&](const Vec3& p) { return middle + Vec3{c * p[0] - s * p[1], s * p[0] + c * p[1], p[2]}; };
    std::array<Edge, 4> out;
    size_t next = 1;
    for (size_t i = 0; i < 4; i++) {
        const float third = static_cast<float>(i) / 3, at = std::min(third * 0.25f + std::clamp(1 - life, 0.0f, 1.0f) * 0.75f, 1.0f);
        while (next + 1 < path.size() && path[next].at < at) next++;
        const GhostPoint &a = path[next - 1], &b = path[next];
        const float part = (at - a.at) / (b.at - a.at);
        out[i] = {{{world(a.left + (b.left - a.left) * part), 0, 1 - third}, {world(a.right + (b.right - a.right) * part), 1, 1 - third}}};
    }
    return out;
}

std::vector<std::vector<Edge>> boltStrips(const world::SeenBolts& bolts, const Vec3& eye, float time) {
    std::vector<std::vector<Edge>> out;
    const Vec3 toEye = Vec3(bolts.from) - eye;
    if (bolts.pieces < 2 || length(toEye) >= bolts.seen) return out;
    const float last = static_cast<float>(bolts.pieces - 1);
    const double now = static_cast<double>(time) * bolts.quick;
    Vec3 from = bolts.from;
    for (size_t n = 0; n < bolts.ends.size(); n++) {
        const Vec3 way = Vec3(bolts.ends[n]) - from;
        Vec3 side = cross(way, toEye);
        side = side * (bolts.width / std::max(length(side), 1e-10f));
        std::vector<Edge>& edges = out.emplace_back();
        for (int i = 0; i < bolts.pieces; i++) {
            const bool end = i == 0 || i + 1 == bolts.pieces;
            Vec3 at = from + way * (static_cast<float>(i) / last);
            if (i && (!end || bolts.loose)) {
                const double place = static_cast<double>(n + 1) + static_cast<double>(i + 1) / (bolts.pieces + 1) * 10.0;
                const auto part = [&](double x, double y) { return world::noise(x, y, now) * 2.0 - 1.0; };
                at = at + Vec3(rotate(bolts.turn, {part(0, place) * bolts.far.x, part(place, 0) * bolts.far.y, part(place, place) * bolts.far.z}));
            }
            const Vec3 by = end ? side * 0.1f : side;
            edges.push_back({AirCorner{at + by, 0, end ? 0.5f : 1.0f}, AirCorner{at - by, 0, end ? 0.5f : 0.0f}});
        }
        from = bolts.ends[n];
    }
    return out;
}

uint32_t ghostShade(float life) { return static_cast<uint32_t>(std::nearbyint(std::clamp(life, 0.0f, 1.0f) * 200)); }

std::vector<std::vector<Edge>> flashStrips(const world::SeenFlash& flash, const Vec3& eye, uint32_t chance) {
    std::vector<std::vector<Edge>> out;
    if (flash.meets.empty()) return out;
    world::Random random(chance);
    const auto part = [&] { return static_cast<float>(random.next()) * 1.5259255e-05f; };  // 0 to 0.5
    const auto aside = [&](float most) {
        Vec3 by;
        for (float& v : by) v = (static_cast<float>(random.next()) * 6.103702e-05f - 1) * most;
        return by;
    };
    const Vec3 from = flash.from;
    const size_t n = flash.meets.size();
    bool inTheAir = true;
    for (size_t i = 0; i < std::min<size_t>(n, 4); i++) inTheAir &= length(Vec3(flash.meets[i].normal)) == 0;
    for (size_t i = 0; i < 4; i++) {
        const Vec3 at = flash.meets[i % n].at, normal = flash.meets[i % n].normal;
        Vec3 way = at - from;
        if (inTheAir) way = way + aside(2);
        Vec3 side = cross(way, from - eye);
        side = side * (0.1f / std::max(length(side), 1e-10f));
        const bool ends = length(normal) != 0;
        const auto sparks = [&](const Vec3& where, const Vec3& along) {
            const float size = length(along);
            const Vec3 out1 = along * (1 / size);
            const Vec3 b = Vec3(physics::anyNormalTo(out1)) * 0.5f, a = cross(b, out1);
            for (int k = 0; k < 4; k++) {
                const float angle = static_cast<float>(random.next()) * 0.00019175345f;
                const float near = (part() + 0.25f) * size, far = part() * size + near;
                const Vec3 d = out1 + a * std::cos(angle) + b * std::sin(angle), tip = d * far + where;
                const auto corner = [](const Vec3& p) { return AirCorner{p, 0.125f, 0.125f}; };
                out.push_back({{corner(tip - d * near), corner(tip - side)}, {corner(tip + side), corner(tip + d * (2 * near))}});
            }
        };
        if (i == 0) sparks(from, way * (1 / std::max(length(way), 1e-10f)));
        if (i < n && ends) sparks(at, normal);
        std::vector<Edge>& line = out.emplace_back();
        for (int k = 0; k < 8; k++) {
            const float t = static_cast<float>(k) * 0.14285715f, u = t * (ends ? 0.25f : 1.0f);
            Vec3 p = way * t + from;
            if (k && (k < 7 || !ends)) p = p + aside(0.375f);
            line.push_back({AirCorner{p + side, u, 1}, AirCorner{p - side, u, 0}});
        }
    }
    return out;
}

std::vector<FogRing> fogRings(const world::SeenFog::View& v, const Vec3& eye, float time) {
    std::vector<FogRing> out;
    const float low = v.bottom - 8, high = v.top + 32;
    if (!(eye[2] < high && eye[2] > low)) return out;
    float strength = 1;
    if (eye[2] > v.top) strength = (eye[2] - high) / (v.top - high);
    else if (eye[2] < v.bottom) strength = (eye[2] - low) / (v.bottom - low);
    strength *= 0.375f * std::max(1 - std::abs(v.ground - v.bottom) * 0.5f, 0.0f);

    constexpr float kRadius[2] = {38, 44}, kTurns[2] = {-5, 7};  // 0x27b2c4, 0x27b2cc
    constexpr float kSpeeds[4] = {0.1425f, 0.16125f, 0.12f, 0.105000004f};
    constexpr float kPi = std::numbers::pi_v<float>;
    float away[2];
    for (size_t k = 0; k < 2; k++) away[k] = std::hypot(eye[0] - v.centres[k][0], eye[1] - v.centres[k][1]);
    // The first two go with the camera and get stronger the farther it is from the others, which stay behind. When it has left
    // one, they change places
    std::array<size_t, 4> order{0, 1, 2, 3};
    if (away[0] < away[1]) std::swap(order[2], order[3]);
    for (const size_t ring : order) {
        const size_t k = ring & 1;
        const bool stays = ring >= 2;
        FogRing& r = out.emplace_back();
        r.speed = 2 * k + (v.other[k] != stays);
        const float gone = away[k] / kRadius[k], back = stays ? 0.875f : 0;
        const float x = eye[0] + (v.centres[k][0] - eye[0]) * back, y = eye[1] + (v.centres[k][1] - eye[1]) * back;
        r.alpha = static_cast<uint32_t>(std::nearbyint((stays ? 1 - gone : gone) * strength * 255));
        const double phase = static_cast<double>(time) * kSpeeds[r.speed];  // time began at 8192
        const auto first = static_cast<float>((phase * 0.25 - std::nearbyint(phase * 0.25)) * 2 * kPi);
        const float top = v.top + static_cast<float>(std::sin(phase));
        for (size_t i = 0; i < r.edges.size(); i++) {
            const float angle = first + static_cast<float>(i) * kPi / 4;
            const float c = std::cos(angle) * kRadius[k], s = std::sin(angle) * kRadius[k], u = static_cast<float>(i) * kTurns[k] * 0.125f;
            r.edges[i] = {AirCorner{{x + c, y + s, v.bottom}, u, 0}, AirCorner{{x + c * 1.25f, y + s * 1.25f, top}, u, 1}};
        }
    }
    return out;
}

void rainDrops(std::vector<RainDrop>& out, float level, uint32_t ticks, const Camera& camera, float aspect) {
    const Vec3 &eye = camera.place.position, &ahead = camera.place.axis[2];
    float least[2] = {eye[0], eye[1]}, most[2] = {eye[0], eye[1]};
    for (const float right : {-1.0f, 1.0f})
        for (const float up : {-1.0f, 1.0f}) {
            const Vec3 corner = eye + (ahead + camera.place.axis[0] * (right * aspect / camera.upwards()) + camera.place.axis[1] * (up / camera.upwards())) * 20.0f;
            for (size_t i = 0; i < 2; i++) least[i] = std::min(least[i], corner[i]), most[i] = std::max(most[i], corner[i]);
        }
    const auto cell = [](float at) { return static_cast<int32_t>(std::nearbyint(at)); };
    const Vec3 way{-0.375f, 0, 0.75f};
    Vec3 side = cross(way, ahead);
    side = side * (0.0625f / (length(side) + 1.5258789e-05f));
    for (int32_t i = cell(least[0] * 0.25f - 0.5f); i <= cell(most[0] * 0.25f + 0.5f); i++)
        for (int32_t j = cell(least[1] * 0.25f - 0.5f); j <= cell(most[1] * 0.25f + 0.5f); j++) {
            const uint32_t own = 0x269ec3u + static_cast<uint32_t>(i) * 0x6640e21u + static_cast<uint32_t>(j) * 0x653ba3u;
            const uint32_t clock = (own >> 16) + ticks, fall = clock >> 6;
            const uint32_t chance = (fall * 0x997b73u + 0x269ec3u) >> 16;
            const float part = static_cast<float>(clock & 63) / 64;
            const Vec3 at{12 * part - 6 + (static_cast<float>(chance >> 4 & 15) - 7.5f) * 0.26666668f + 4 * static_cast<float>(i),
                          4 * static_cast<float>(j) + (static_cast<float>(chance & 15) - 7.5f) * 0.26666668f, level + 24 - 24 * part};
            out.push_back({uint64_t{static_cast<uint32_t>(i) & 0xffff} << 48 | uint64_t{static_cast<uint32_t>(j) & 0xffff} << 32 | fall,
                           {AirCorner{at + side * 2.0f - way, -0.5f, 1}, AirCorner{at - side * 2.0f - way, 1.5f, 1}, AirCorner{at + way * 2.45f, 0.5f, -0.725f}}});
        }
}

std::array<AirCorner, 6> rainSplash(const world::SeenRain::View& view) {
    const Vec3 on = view.splash;
    const float size = view.since / 0.125f * 0.2625f + 0.175f;
    const Vec3 above = on + Vec3{0, 0, view.since / 0.125f * 0.175f};
    return {AirCorner{on + Vec3{-0.175f, 0.35f, 0}, -0.5f, 1}, AirCorner{on + Vec3{-0.175f, -0.35f, 0}, 1.5f, 1}, AirCorner{on + Vec3{0.42875f, 0, 0}, 0.5f, -0.725f},
            AirCorner{above + Vec3{2 * size, -size, 0}, -0.5f, 1}, AirCorner{above + Vec3{-2 * size, -size, 0}, 1.5f, 1}, AirCorner{above + Vec3{0, 2.45f * size, 0}, 0.5f, -0.725f}};
}

Transform arrowPlace(const Camera& camera, const Vec3& car, const Vec3& goal, float aside, float up) {
    const Vec3 &right = camera.place.axis[0], &above = camera.place.axis[1], &ahead = camera.place.axis[2];
    const Vec3 way = goal - car, left = right * -1.0f;
    const float turn = std::atan2(dot(way, left), dot(way, ahead)), c = std::cos(turn), s = std::sin(turn);
    constexpr float kAway = 1.5f;
    const float line = kAway * 2 / (camera.upwards() * 480);
    return {camera.place.position + ahead * kAway + right * (aside * line) + above * (up * line), {left * s + ahead * c, left * c - ahead * s, above}};
}

float arrowSize(float left) {
    if (left <= 0) return 1;
    const float part = 1 - left / 0.375f;
    const auto piece = [](float t, float a, float b, float c) {
        const float rest = 1 - t;
        return rest * rest * a + 2 * rest * t * b + t * t * c;
    };
    if (part <= 1.0f / 3) return piece(part * 3, 1, 3, 1.75f);
    if (part <= 2.0f / 3) return piece((part - 1.0f / 3) * 3, 1.75f, 0.5f, 0.75f);
    return piece((part - 2.0f / 3) * 3, 0.75f, 1, 1);
}

void spriteCorners(std::vector<AirCorner>& out, const SpriteForm& form, const Transform& frame, std::span<const SpriteSpot> spots, const Camera& camera) {
    const float width = form.width, length = form.width * form.longer;
    if (!(width > 0) || !(length > 0)) return;
    // All in the view: to the left, up, ahead
    const auto seen = [&](const Vec3& v) { return Vec3{-dot(v, camera.place.axis[0]), dot(v, camera.place.axis[1]), dot(v, camera.place.axis[2])}; };
    const auto inFrame = [&](const Vec3& v) { return frame.axis[0] * v[0] + frame.axis[1] * v[1] + frame.axis[2] * v[2]; };
    const auto corner = [&](const Vec3& p, float u, float v) {
        out.push_back({camera.place.position - camera.place.axis[0] * p[0] + camera.place.axis[1] * p[1] + camera.place.axis[2] * p[2], u, v});
    };
    // One triangle around the picture: `side` to its corners, `on` to where it points
    const auto triangle = [&](const Vec3& p, const Vec3& side, const Vec3& on) {
        corner(p + side * 2.0f - on, 1, -0.5f), corner(p - side * 2.0f - on, 1, 1.5f), corner(p + on * 2.45f, -0.725f, 0.5f);
    };
    const auto unit = [](const Vec3& v) {  // 0x1e34a0
        const float square = v[0] * v[0] + v[1] * v[1];
        return square > 0 ? v * (1 / std::sqrt(square)) : Vec3{0, 1, 0};
    };
    uint32_t chance = form.chance;
    const auto next = [&] { return chance = chance * 0x343fd + 0x269ec3; };
    const Vec3 origin = seen(frame.position - camera.place.position);
    for (const SpriteSpot& spot : spots) {
        const Vec3 p = origin + seen(inFrame(spot.place));
        Vec3 side{0, 1, 0}, on{1, 0, 0};
        switch (form.kind) {
            case SpriteKind::Upright: break;
            case SpriteKind::AnyTurn: {
                const uint32_t r = next();
                const float angle = static_cast<float>(r >> 17 & 0xff) * (std::numbers::pi_v<float> / 128);
                side = {std::cos(angle), std::sin(angle), 0};
                on = r & 0x100 ? Vec3{side[1], -side[0], 0} : Vec3{-side[1], side[0], 0};
                break;
            }
            case SpriteKind::AlongSpeed: {
                const uint32_t r = next();
                const Vec3 v = seen(inFrame(spot.speed));
                on = unit({v[0], v[1], 0});
                side = r & 0x20000 ? Vec3{-on[1], on[0], 0} : Vec3{on[1], -on[0], 0};
                break;
            }
            case SpriteKind::AsLongAsSpeed: {
                const Vec3 v = seen(inFrame(spot.speed)) * 0.0625f;
                on = {v[0], v[1], 0}, side = unit({-v[1], v[0], 0});
                break;
            }
            case SpriteKind::InFrame: on = seen(frame.axis[1]), side = seen(frame.axis[0]); break;
            case SpriteKind::Streak: {
                const Vec3 way = seen(inFrame(spot.speed)) * (form.longer * 0.0625f);
                Vec3 across{0, width, 0}, front{width, 0, 0}, back = front;
                if (dot(way, way) > width * width) {
                    const auto whole = [](const Vec3& v) {  // 0x1e2810
                        const float size = rerun::length(v);
                        return size > 0 ? v * (1 / size) : Vec3{0, 0, 1};
                    };
                    across = whole(cross(way, p)) * width;
                    const Vec3 ahead = whole(cross(p, across));
                    const float along = dot(ahead, way);
                    front = along * 0.5f >= width ? way * 0.5f : ahead * width;
                    back = along >= width ? way : ahead * width;
                }
                corner(p + across, 1, 0), corner(p + front, 0, 0), corner(p - across, 0, 1);
                corner(p - back, 1, 1), corner(p + across, 1, 0), corner(p - across, 0, 1);
                continue;
            }
            case SpriteKind::OnScreen: return;
        }
        triangle(p, side * length, on * width);
    }
}

}  // namespace rerun::view
