#pragma once
// The triangles that the arenas' and cars' functions make for each picture: lines behind fast things, mist, rain. Shapes only,
// Effects draws them.
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "view/bend.h"
#include "view/camera.h"
#include "world/picture.h"

namespace rerun::view {

struct AirCorner {
    Vec3 place;
    float u = 0, v = 0;
};

// 0x590e0: none on a side that turns towards the camera, nor on the one away from it
bool lineShows(const world::SeenSpeedLine& line, const Vec3& eye);
uint32_t lineColour(const world::SeenSpeedLine& line);  // black
constexpr size_t kLinePoints = 5;
std::array<Vec3, kLinePoints> linePoints(const world::SeenSpeedLine& line);
using Edge = std::array<AirCorner, 2>;
// 0x112180: a flat strip along the points that turns to the eye, `width` to each side
template <size_t Points>
std::array<Edge, Points> lineEdges(const std::array<Vec3, Points>& points, const Vec3& eye, float width) {
    std::array<Edge, Points> out;
    for (size_t i = 0; i < Points; i++) {
        const Vec3 along = points[std::min(i + 1, Points - 1)] - points[i ? i - 1 : 0];
        Vec3 side = cross(along, points[i] - eye);
        side = side * (width / std::max(length(side), 0.03125f));
        const float u = i + 1 == Points ? 1 : static_cast<float>(i) * 0.5f / (Points - 2);
        out[i] = {AirCorner{points[i] + side, u, 1}, AirCorner{points[i] - side, u, 0}};
    }
    return out;
}

// 0x68ce0: four lines over the head of an angry driver that fly up and fade. They keep their size in the picture
struct FumeLines {
    uint32_t colour = 0;
    float width = 0;
    std::array<std::array<Vec3, 3>, 4> lines;
};
std::optional<FumeLines> fumeLines(const world::SeenFume& fume, const Camera& camera);

// 0x99610: eight lines in a fan before a vacuum's mouth, that bend and fly into it, each a bit later than the one beside it
struct SuctionLine {
    uint32_t colour = 0;  // black
    std::array<Vec3, kLinePoints> now, before;  // a step ago, also when it has begun anew since then
};
std::array<SuctionLine, 8> suctionLines(const world::SeenSuction& seen, float time, float step);

// 0x623b0: three lines on each side of a chainsaw's blade, that move away from it and fade
struct SawLine {
    uint32_t colour = 0;  // black
    std::array<Vec3, 3> now, before;
};
std::array<SawLine, 6> sawLines(const world::SeenSaw& seen, const Vec3& eye, float time, float step);

// 0x111bb0: a flat strip that turns to the eye, `width` to each side; none if the eye looks along it
std::optional<std::array<Edge, 2>> rodEdges(const Vec3& from, const Vec3& to, const Vec3& eye, float width);

// 0x9d820: it turns about its way
using RingEdges = std::array<Edge, 16>;
RingEdges ringEdges(const world::SeenRing& ring);

// 0x93d30: the wind of a tornado, eight bands around the bent frame. `now`: the time of the step that the picture is made for, so that a band one step
// before, at `time`, goes on from there without a jump in its texture
using WhirlBands = std::array<std::array<Edge, 8>, 8>;
WhirlBands whirlBands(const Bend& bend, float time, float now);

// 0xbe0c0: one of the rings of a saucer's beam
RingEdges beamEdges(const world::SeenBeam& beam, const world::SeenBeam::Ring& ring);

// 0xa3bf0: four lines that jump about, and sparks where they begin and end. `chance`: the state of the random numbers that it takes
// dwGhostFx. The strip lies in a mesh, corners two by two (0x5d850); `at` is how much of its length comes before
struct GhostPoint {
    Vec3 left, right;
    float at = 0;
};
std::vector<GhostPoint> ghostPath(const pita::Mesh& mesh);
// 0x5d090: a quarter of the strip that goes along it as the life ends, while its place comes to 3 m before the camera. It stands upright and turns as the camera does
std::array<Edge, 4> ghostStrip(std::span<const GhostPoint> path, const Vec3& place, float life, const Camera& camera);
uint32_t ghostShade(float life);  // of red, green and blue

std::vector<std::vector<Edge>> flashStrips(const world::SeenFlash& flash, const Vec3& eye, uint32_t chance);

// HD 0x177220, 0x1895b0. One strip for each bolt; none when they are too far away
std::vector<std::vector<Edge>> boltStrips(const world::SeenBolts& bolts, const Vec3& eye, float time);

// 0x5c470. In the order in which they are drawn
struct FogRing {
    size_t speed = 0;  // which of four: a ring keeps its own when it changes its place with another, so that nothing jumps
    uint32_t alpha = 0;
    std::array<Edge, 9> edges;
};
std::vector<FogRing> fogRings(const world::SeenFog::View& view, const Vec3& eye, float time);

// 0x5b390. Drops for each 4 x 4 m on the ground that the camera has in front of it up to 20 m; the original leaves out those
// whose middle is beside the picture
struct RainDrop {
    uint64_t number = 0;  // its place and which one it is there: the same while it falls
    std::array<AirCorner, 3> corners;
};
void rainDrops(std::vector<RainDrop>& out, float level, uint32_t ticks, const Camera& camera, float aspect);
std::array<AirCorner, 6> rainSplash(const world::SeenRain::View& view);

// 0x7c500: an arrow in the picture, 1.5 m before the eye, that turns to the goal as if both lay on one level with it. `aside` and
// `up`: from the picture's middle, in lines of 480
Transform arrowPlace(const Camera& camera, const Vec3& car, const Vec3& goal, float aside, float up);
float arrowSize(float left);  // 0x7c760: another goal makes it bigger, `left` seconds more of 0.375

// 0x113300: the pictures of rtf_sprite. Those that turn any way or to any side take that from numbers of their own
enum class SpriteKind : uint8_t {
    Upright,
    AnyTurn,
    AlongSpeed,
    AsLongAsSpeed,
    Streak,    // from where it was 1/16 s ago on; a square as long as it is slow
    InFrame,   // the only one that does not look at the eye: flat between the frame's first two axes
    OnScreen,  // not a thing of the world
};
struct SpriteForm {
    SpriteKind kind = SpriteKind::Upright;
    float width = 0, longer = 1;  // half of it, and how many times that along the other side
    uint32_t chance = 0;          // which numbers; the original takes its function's address
};
struct SpriteSpot {
    Vec3 place, speed;  // along the axes of the frame, seen from it
};
// Three corners for each triangle; a streak has two of them. Nothing for one without a size
void spriteCorners(std::vector<AirCorner>& out, const SpriteForm& form, const Transform& frame, std::span<const SpriteSpot> spots, const Camera& camera);

}  // namespace rerun::view
