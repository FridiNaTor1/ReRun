#pragma once
// What is left of a pack on one side of a plane: its finest mesh and its shapes, as it is at rest and not bent. 0x1b91a0
#include <memory>
#include <span>

#include "physics/body_data.h"
#include "pita/pack.h"

namespace rerun::physics {

struct Plane {
    V3 normal;
    f32 way;  // a point is on the side that is kept when normal times it and this make more than 0
};

struct Half {
    std::unique_ptr<pita::Pack> pack;  // `form` with the mesh and the shapes on its first frame, their middle in its origin
    V3 middle;                         // where that middle was, in the root of `whole`, times -1
    bool solid = false;                // it has a shape
};
struct CutPart {
    const pita::Pack* pack;
    Pose place;  // in the root of the victim
};

Half halfOf(const pita::Pack& whole, const pita::Pack& form, const Plane& plane, std::span<const CutPart> parts = {},
            std::span<const Shape> xboxCar = {});

}  // namespace rerun::physics
