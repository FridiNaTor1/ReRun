#pragma once

#include "physics/soft_body.h"
#include "world/world.h"

namespace rerun::funcs {

// PS2 0x1a15f0. The foot stays in place. The middle bows inwards as the top leans to each of four corners.
inline void dance(world::Frame& frame) {
    if (!frame.body || !frame.body->active) return;
    auto& world = frame.world;
    const auto& beat = world.beat;
    frame.pack->setSignal(1, beat.pulse() ? 1 : 0.375f);
    if (!world.onAScreen(frame.place().position, 128)) return;

    auto& bodies = world.space->softBodies();
    if (!bodies.ownShape(*frame.body) && frame.shared->data.byte(0x2f) != physics::SoftForm::Curved) return;
    auto& soft = bodies.force(*frame.body);
    if (soft.form().kind != physics::SoftForm::Curved) return;
    if (soft.priority < 8) {
        soft.priority = 7;
        soft.setSpring(6, 0.375);
    }
    const auto axis = soft.form().axis;
    const double amplitude = frame.shared->data.number(0x5c) * soft.shape->half[axis] * (beat.pulse() ? 0.25 : 0.125) * beat.strength();
    const auto sway = beat.sway();
    physics::V3 top;
    top[axis] = -0.5 * std::abs(amplitude);
    top[(axis + 1) % 3] = amplitude * (sway & 2 ? 0.75 : -0.75);
    top[(axis + 2) % 3] = amplitude * ((sway + 1) & 2 ? 0.75 : -0.75);
    physics::V3 middle = top * (beat.pulse() ? -0.625 : -0.375);
    middle[axis] = -middle[axis];
    if (const auto by = soft.bent({physics::V3{}, middle, top}, true))
        soft.push(*by, physics::f32(soft.spring.way / (physics::kStepRate - soft.spring.speed)));
}

}  // namespace rerun::funcs
