#include "funcs/sight.h"

#include <cmath>

#include "funcs/arena.h"
#include "physics/body.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

// Its middle in sight, or one of four corners of its box. The original takes the box as it is around the car's own middle, without the car's place in
// the arena, and of the eight corners the four that are farthest away; and each ray after one that met something begins where that one ended, as the
// ray's record holds its beginning and its end in the same place
bool inSight(const world::World& world, const V3& from, const world::Pack& car) {
    const auto sees = [&](const V3& at, V3& begin, double length2) {
        V3 along = at - from;
        normalize(along);
        physics::Ray ray{begin, along, std::sqrt(length2)};
        ray.onlyFixed = true;
        ray.meets = {false, false, false, true};
        ray.without = car.body.get();
        physics::RayHit hit;
        if (!world.space->ray(ray, hit)) return true;
        begin = hit.point;
        return false;
    };
    // The three sums of squares round to 32 bits in three different places
    const auto rounded = [](double v) { return f32(v).value() * static_cast<double>(f32(v)); };
    const auto square = [](double v) { return v * v; };
    const auto way = [&](const V3& at, int i) { return static_cast<double>(at[i]) - from[i]; };
    V3 begin = from;
    const V3& middle = car.root().place().position;
    if (sees(middle, begin, square(way(middle, 2)) + square(way(middle, 1)) + rounded(way(middle, 0)))) return true;
    begin = from;
    V3 low, high;
    edgesAtRest(car, low, high);
    std::array<V3, 8> corners;
    std::array<f32, 8> far;
    for (size_t i = 0; i < 8; i++) {
        const auto side = [&](size_t bit) { return i >> bit & 1 ? -1.0 : 1.0; };
        const f32 middleY = (static_cast<double>(low.y) + high.y) * 0.5, middleZ = (static_cast<double>(low.z) + high.z) * 0.5;
        const f32 sizeZ = static_cast<double>(high.z) - low.z;
        corners[i] = {side(0) * (static_cast<double>(high.x) - low.x) * 0.5 + (static_cast<double>(low.x) + high.x) * 0.5,
                      side(1) * (static_cast<double>(high.y) - low.y) * 0.5 + middleY, side(2) * sizeZ * 0.5 + middleZ};
        far[i] = square(way(corners[i], 0)) + square(way(corners[i], 1)) + rounded(way(corners[i], 2));
    }
    for (size_t i = 0; i < 8; i++)
        for (size_t j = 0; j < 8; j++)
            if (far[j] < far[i]) std::swap(corners[i], corners[j]), std::swap(far[i], far[j]);
    for (size_t i = 0; i < 4; i++)
        if (const V3& p = corners[i]; sees(p, begin, rounded(way(p, 0)) + rounded(way(p, 1)) + square(way(p, 2)))) return true;
    return false;
}

}  // namespace rerun::funcs
