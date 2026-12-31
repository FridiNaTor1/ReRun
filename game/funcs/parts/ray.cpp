#include "funcs/ray.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void wag(world::World& world, physics::SoftBody& body, physics::Axes& axes) {
    if (body.priority <= 4) body.priority = 4, body.setSpring(16, 0.375f);
    axes[2].y = (world.ticks() >> 2 & 1) * 0.25 - 0.125 + axes[2].y;
    axes[2].z = (world.ticks() >> 3 & 1) * 0.25 + axes[2].z;
    physics::SoftPoints way = body.rest({0, physics::SoftForm::Straight});
    for (V3& p : way.at) {
        const V3 to = fromAxes(axes, p);
        p = {static_cast<double>(to.x) - p.x, static_cast<double>(to.y) - p.y, static_cast<double>(to.z) - p.z};
    }
    body.push(way, f32(body.spring.way / (world.space->softBodies().time.rate - body.spring.speed)));
}

}  // namespace rerun::funcs
