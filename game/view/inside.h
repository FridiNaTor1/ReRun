#pragma once
// Whether an eye is inside a thing. From there none of its sides is seen, for they face outwards, but its whole outline, whose sides face inwards: the
// picture is black. The original goes black, too; ours leaves that thing's outline out for this view (Scene::draw).
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "math/transform.h"
#include "pita/pack.h"

namespace rerun::view {

struct Posed;
struct Camera;

// The triangles of a mesh, sorted so that a ray through them meets few of them
class Inside {
public:
    explicit Inside(const pita::Mesh& mesh);
    // Whether the picture of this camera begins in the thing, which stands as `thing` says, and some of its sides are seen from behind
    bool holds(const Posed& thing, const Camera& camera, float aspect) const;
    struct Sides {
        int ways = 0;  // of six from one place, askew: those that go out more often than in. No more are counted than needed
        int seen = 0;  // of 25 places of the picture: those where the nearest of its sides is seen from behind
    };
    Sides sides(const Posed& thing, const Camera& camera, float aspect) const;
    static bool around(const Sides& sides);

private:
    struct Triangle {
        Vec3 corner, toSecond, toThird;
    };
    struct Box {
        Vec3 low, high;
        uint32_t first = 0, count = 0;  // triangles; none: two more boxes, the next one and the one at `first`
    };
    struct Frame {
        uint32_t root = 0;  // in boxes_
        Vec3 middle{};
        float radius = -1;  // none of its own
    };
    struct Ray {
        Vec3 from, along;
    };
    // What a ray goes through: how often out of it less how often into it, and the nearest of them, counted in lengths of `along`
    struct Crossed {
        int out = 0;
        float nearest = 1e9f;
        bool behind = false;  // the nearest is seen from behind
    };
    uint32_t sort(uint32_t first, uint32_t count, int depth);
    void cross(const Ray& ray, uint32_t root, Crossed& crossed) const;
    static void cross(const Ray& ray, const Triangle& triangle, Crossed& crossed);

    std::vector<Frame> frames_;
    std::vector<Triangle> triangles_;
    std::vector<Box> boxes_;
    std::vector<std::array<Vec3, 3>> loose_;  // between several frames, in the frames of looseFrames_
    std::vector<std::array<uint8_t, 3>> looseFrames_;
};

}  // namespace rerun::view
