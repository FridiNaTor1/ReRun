#pragma once
// A sharp weapon cuts a pack in two (0x1ba890): Gunship, Bat, Axe, Buzz Saw
#include "physics/space.h"
#include "world/pack.h"

namespace rerun::funcs {

// A detached copy for a finishing effect. The driver can leave and respawn independently.
world::Ref<world::Pack> wreckBody(world::Pack& car);

// `blade` moves in the plane with this normal and cuts `victim` where it goes through it. The two halves are made from the batch `into`, fly apart and go after
// 8 seconds; the victim itself is destroyed by `damager` with `weapon`. `drag`: how much of the blade's speed the halves get
void slice(world::Pack& victim, world::Frame& blade, const physics::V3& normal, std::string_view into, float drag, world::Pack* damager, world::Object* weapon, int points);

}  // namespace rerun::funcs
