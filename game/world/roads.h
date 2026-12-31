#pragma once
// Roads: paths that follow one another (rtf_path with the same number) as one bent space, in which a place is so far along, so far to the side
// and so high above. The level's file has things that lie along one; when it starts they are put there and bent with it. The disc has one, the
// fuse in the second desert arena
#include <vector>

#include "physics/space.h"

namespace rerun::world {

class Path;
class World;

struct RoadPiece {
    physics::f32 length, inverse;  // +4, +8
    // +c, +3c: the first holds the curve's place and square, the second its way and cube; in the axes how the two gates' y and z go over
    // into each other
    physics::AxesPlace still, moving;

    explicit RoadPiece(const Path& path);
    RoadPiece(physics::f32 along, const physics::AxesPlace& from, const physics::AxesPlace& to);  // 0x1cb200: x of the axes: the curve's ways
    physics::V3 place(const physics::V3& p) const;                                                // 0x1cae90
    physics::AxesPlace place(const physics::AxesPlace& p) const;                                  // 0x1cb2f0: axes not of length 1
};

struct Road {
    uint8_t number = 0, part = 0;  // `part`: which of those with this number
    std::vector<RoadPiece> pieces;
    physics::f32 length = 0;

    physics::V3 place(physics::V3 p) const;                 // 0x1cc0a0
    physics::AxesPlace place(physics::AxesPlace p) const;  // 0x1cbfc0

private:
    // `along` comes back from the piece's start. A place counts on in full precision, a pose does not
    template <typename T>
    const RoadPiece& pieceAt(T& along) const;
};

std::vector<Road> joinRoads(World& world);                       // 0x1ccb90
void placeAlong(World& world, const std::vector<Road>& roads);  // 0x186261, 0x1cc150

}  // namespace rerun::world
