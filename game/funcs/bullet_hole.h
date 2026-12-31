#pragma once
// A thing that leaves a hole in what it hits (dp_BulletHole, 0x27c360). The hole is a pack of its own that hangs on the hit frame
#include <optional>

#include "world/pack.h"

namespace rerun::funcs {

struct MetPlace {
    world::Frame* frame;
    physics::Pose at;  // in that frame, x away from the surface
};
// 0x92b10: where something that flies so meets the picture of what `hit` belongs to; nothing: not within 12 from 4 before `point`
std::optional<MetPlace> meetAt(world::World& world, const world::Frame& hit, const physics::V3& point, const physics::V3& speed);

class BulletHole final : public world::Func {
public:
    using Func::Func;

    struct Shared : world::SharedFunc {
        using SharedFunc::SharedFunc;
        std::string hole;  // +34
        void load(world::Fields&) override;
    };

    using Place = MetPlace;
    std::optional<Place> holeAt(const world::Frame& hit, const physics::V3& point, const physics::V3& speed) { return funcs::meetAt(world, hit, point, speed); }  // vtable +20

    physics::Answer contact(const physics::Contact&) override;  // from 0x92910
};

// l1_frame +e0: where a frame stands in its pack, whose root is at 0, when nothing has moved (0x1c0ab0)
physics::Pose restInPack(const physics::PackData& pack, size_t frame);

}  // namespace rerun::funcs
