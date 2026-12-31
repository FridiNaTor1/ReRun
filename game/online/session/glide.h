#pragma once
#include <array>
#include <map>
#include <vector>

#include "world/picture.h"

namespace rerun::online::session {

// Only the picture is changed, once for each local step. Everything goes on from where the last picture had it, and comes to where it
// really is within the next ones. Two things need that: a correction, when the others did not do what was expected, and a step more or less
// than one since the last picture. That one would show the same stretch again, or leave one out. Never across a respawn.
class Glide {
public:
    void show(world::Picture& picture);
    void reset() { objects_.clear(), cameras_.clear(), parts_.clear(); }

private:
    static constexpr size_t kCorrected = 5, kLate = 12;  // steps until it is right
    static constexpr uint32_t kMost = 6;  // steps; after a real halt it is simply somewhere else
    struct Last {
        uint32_t step = 0, jumps = 0;
        bool goesOn = false;  // from the picture before
        physics::Pose now;  // as it is in the match
        physics::V3 before;
        physics::V3 offsetBefore, angleBefore;
        std::array<physics::V3, kLate> offsets{}, angles{};  // of this step and the next ones
        bool still() const;
    };
    static Last follow(const Last* previous, uint32_t step, uint32_t jumps, const physics::Pose& before, const physics::Pose& now);
    // A frame of a thing as it was shown, seen from the thing's root: a bent body, and what sits on it
    struct Part {
        std::vector<physics::V3> now, offsets;  // its place, then the shape; what is still added to each in the picture
    };
    struct Parts {
        uint32_t top = 0;
        std::vector<Part> all;
    };
    std::map<uint32_t, Parts> parts_;  // by the pack's number
    Parts shape(world::Picture& picture, const world::SeenPack& pack, const Last& root) const;
    std::map<uint32_t, Last> objects_;
    std::vector<Last> cameras_;
};

}  // namespace rerun::online::session
