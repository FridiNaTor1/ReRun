#pragma once
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <vector>

#include "match/driver.h"
#include "match/input.h"

namespace rerun {
class LevelData;
namespace match {
struct MatchSetup;
}
namespace physics {
struct Ray;
struct RayHit;
}

namespace world {
class World;
class ActorNumbers;
class Camera;
struct Picture;

// One match that can go back. The LevelData must outlive it. Only borrow from
// world() until the next step or restore. Never keep a Ref across either.
class Memory final {
public:
    Memory(const LevelData& data, const match::MatchSetup& setup, bool numberActors = false);
    const ActorNumbers& actors() const;
    ActorNumbers& actors();  // mutate only inside correct(), so bindings roll back too
    ~Memory();
    Memory(const Memory&) = delete;
    Memory& operator=(const Memory&) = delete;

    const World& world() const { return *world_; }
    void step(std::span<const match::PlayerInput> inputs, std::span<const match::DriverChange> changes = {});
    // Corrections run under the same allocation mark as a step. No pointer or
    // owning reference into this world may escape the callback.
    void correct(const std::function<void(World&)>& apply);
    void quiet();
    // World::besideCamera. What goes beside it does not go back with the match
    void beside(const std::function<void(size_t, Camera&, const std::function<bool(const physics::Ray&, physics::RayHit&)>&)>& with);
    void halted(uint32_t steps);  // in the menus, as play::RunningMatch has it: the music's beat went on
    // Use this instead of world().see(). The renderer may keep cut meshes
    // longer than the step, even after the world has gone back.
    void see(Picture& out) const;
    // For tests, and always on in debug builds: freed memory of a match is overwritten, and a picture that
    // changes anything in the match throws. What a picture made there would come from ordinary memory: a
    // checkpoint would bring back its address after a predicted step has already given it back.
#ifdef NDEBUG
    static inline bool strict = false;
#else
    static inline bool strict = true;
#endif

    void keep(size_t slot = 0);
    void back(size_t slot = 0);
    size_t used() const;
    size_t liveBlocks() const;  // allocations still owned, excluding reusable space in used()
    std::span<const std::byte> bytes() const;
    std::span<const std::byte> kept(size_t slot = 0) const;

private:
    struct Slice;
    struct Scenery;
    struct Copy {
        std::unique_ptr<std::byte[]> data;
        size_t size = 0, room = 0;
    };
    std::unique_ptr<Slice> slice_;
    std::unique_ptr<World> world_;
    // Outside the simulation and its hash, inside a checkpoint. Destroy the
    // weak references before releasing the world.
    struct Actors;
    std::unique_ptr<Actors> actors_;
    std::vector<Scenery> scenery_;
    std::vector<Copy> copies_;
};

}  // namespace world
}  // namespace rerun
