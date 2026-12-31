#pragma once
// What the world shows of itself after a step, as the things that Scene draws
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include "view/flat.h"
#include "view/scene.h"
#include "world/picture.h"

namespace rerun::view {

class Things {
public:
    // What did not move since the last time is not worked out again. Packs for the screen are left out: they come with the
    // displays of the match.
    const std::vector<Posed>& take(const world::Picture& picture);
    const std::vector<Posed>& all() const { return things_; }
    void paintFlags(Flat& flat);  // on the cars, from the third team on: the disc has flags for two

private:
    struct Known {
        const pita::Pack* pack = nullptr;
        std::vector<physics::Pose> places;
        std::vector<world::SeenBend> bends;  // of those that have one
        uint32_t identity = 0;
        bool is(const world::SeenPack& pack, const world::Picture& picture) const;
    };
    std::vector<Posed> things_, old_;
    std::vector<Known> known_, oldKnown_;
    std::unordered_map<uint32_t, size_t> byIdentity_;  // in old_
};

// world::SeenBall::Stretch: a ball of that size, turned so, pulled along `by`, which goes by its own axes
Bend stretched(const Transform& turned, const Vec3& by, const Vec3& at, float size);

// A camera of the world: its axes go ahead, to the left and up
Camera cameraOf(const world::SeenCamera& seen, size_t player);

}  // namespace rerun::view
