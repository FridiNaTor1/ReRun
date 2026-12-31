#pragma once
// How near two solids are, and where (0x1d9170): the way of Gilbert, Johnson and Keerthi with Johnson's determinants, on the solids'
// corners. A solid reaches `margin` past its corners; as long as the corners themselves stay apart, the answer is exact.
#include "physics/solid.h"

namespace rerun::physics {

enum class Nearness { Apart, Touching, Inside };  // 0, 1, -1; Inside: the corners' hulls themselves meet, so only a rough answer

struct Nearest {
    V3 a, b;    // the nearest points of the two hulls, without the margins
    f32 depth;  // how far the margins reach into each other; Inside: both margins together
    V3 round;   // sum of the normals of round hulls there, pointing from a to b; 0 for those without
    bool onFirstFace = false;  // three different corners of a, PS2 0x1e1060 returns 2
    bool onFace = false;  // three different corners of b carry its point: it lies within a face. PS2 1, HD 0x2c1fac
};

// The starting axis affects how soon the search stops. Later contacts keep
// the axis with the greatest separation found before convergence.
Nearness nearest(const Solid& a, const Solid& b, V3& axis, Nearest& out, bool later = false);

// HD 0x2c2878, PAL 0x1e19d0. Later ray and camera queries.
Nearness nearestLater(const Solid& a, const Solid& b, V3& axis, Nearest& out);

// Which point lies furthest along a way; the first of equals (0x1c9c80)
size_t support(const std::vector<V3>& points, double x, double y, double z);

}  // namespace rerun::physics
