#pragma once
// What packs and levels have in common: the fields of an object by its class record.
#include <string_view>
#include <vector>

#include "pita/pack.h"

namespace rerun::pita {

Reference readReference(ByteReader& in);
References readReferences(ByteReader& in);
Vec3 readVec3(ByteReader& in);
FramePose readKeyPose(ByteReader& in);
Vertex readVertex(ByteReader& in);

// The class's fields, then its parents' (0x1c8560)
void readFields(ByteReader& in, const ClassInfo& info, std::vector<Value>& out, Layout layout);
// A behaviour's named fields of one half (0x191120 shared, 0x1916e0 instance)
void readBehaviourFields(ByteReader& in, const BehaviourClass& behaviour, bool shared, std::vector<Value>& out);

}  // namespace rerun::pita
