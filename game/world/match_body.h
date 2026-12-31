#pragma once

#include "physics/body_data.h"
#include "physics/soft_body.h"

namespace rerun::world {

// Selected once when the level loads. Only the match's copy of the
// physical parameters changes, never the source pack or its pictures.
uint64_t shapeSum(const physics::PackData& body);
void overdriveBody(physics::PackData& body);
void xboxBody(physics::PackData& body);

// A detached wreck uses the Xbox collision shapes. Empty for native Xbox packs and unrecognised geometry.
std::vector<physics::Shape> xboxCutShapes(const pita::Pack& pack);

physics::V3 overdriveMiddle(const physics::PackData& body, const physics::Box& box);
physics::f32 overdriveClearance(const physics::PackData& body, const physics::Box& box);
physics::V3 overdriveMount(std::string_view name, const physics::V3& position);
std::optional<physics::V3> seatOf(const pita::Pack& car, const pita::Pack& driver);
std::optional<physics::V3> overdriveTube(std::string_view name);
double overdriveRear(std::string_view name, double rear);

}  // namespace rerun::world
