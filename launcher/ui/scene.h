#pragma once
// The desert behind every page: sky, mountains, the road, and what lives there.
#include "motion.h"
#include "paint.h"

namespace rerun::ui {

struct Scene {
    float width = 1280;  // of the screen, which is 800 high
    float time = 0;      // seconds since the launcher came up
    float camera = 0;    // how far we have gone to the side; what is far away moves less
    bool calm = false;   // nothing moves
};
void drawScene(Paint& paint, const Scene& scene);

// A puff of dust where something heavy has come down, `age` seconds ago
void dust(Paint& paint, Vec at, float width, float age);

}  // namespace rerun::ui
