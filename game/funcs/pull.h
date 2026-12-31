#pragma once
// Frames that swell and shrink over a time: their soft bodies are pulled in every step (0x1a3c00), before the contacts
#include "physics/soft_body.h"
#include "world/world.h"

namespace rerun::funcs {

// PS2 0x1a1560. Both rounds grow to 2.5 times their size. The mine
// starts on release, a hand throw on the following step.
void growRound(world::World& world, physics::SoftBody& body, float seconds, bool startNow);

// The later versions' is another one (PS2 0x1a0dd0): a spring of 10 a second pulls it towards that shape in every step, beside its own; `loose` and
// `priority` mean nothing there.
// 0x1a3d10: the frame's soft body goes for `growth` (from its shape at rest) for so long; then its spring gets weak (8, 0), the pack wakes, a car
// is taken from its driver for `loose` seconds (0x19e820, with 9), and `then` is called. Nothing while something with a higher priority moves it.
void pull(world::World& world, physics::SoftBody& body, physics::SoftPoints growth, float seconds, float loose, uint8_t priority, world::Call then = {});

// 0x1a3e10: to that many times its size
void pullToSize(world::World& world, physics::SoftBody& body, const physics::V3& size, float seconds, float loose, uint8_t priority,
                world::Call then = {});

// The spring that a function gives a soft body, if nothing stronger moves it in this step. 0x1a7750, 0x1a7770
void swing(physics::SoftBody& body, float seconds, float damping, uint8_t priority = 2);
void spring(physics::SoftBody& body, const physics::SpringGains& force, uint8_t priority = 2);
void swell(physics::SoftBody& body, uint8_t priority, double frequency, double damping);  // 0x1a7720
void push(physics::SoftBody& body, const physics::SoftPoints& by);  // 0x19bed0, so hard that its own spring would hold it that far away

// How the dp_ weapons come and go. 0x98b50: small, and swinging to its size; 0x9cc40: to nothing in so long, then `then`
void comeOut(world::Pack& pack);
void foldAway(world::Pack& pack, float seconds, world::Call then);

}  // namespace rerun::funcs
