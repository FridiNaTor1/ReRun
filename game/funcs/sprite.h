#pragma once
// rtf_sprite (0x2b23dc): one picture that always looks at the camera, or many small ones, the particles of splashes, sparks and dust.
// Particles touch nothing and nothing reads them; only whoever fills them may take random numbers for it.
#include <span>
#include <string_view>
#include <vector>

#include "world/pack.h"

namespace rerun::funcs {

struct Particle {  // 0x18 bytes: both along the axes of the frame, seen from it
    physics::V3 at, speed;
};

class Sprite final : public world::Func {
public:
    using Func::Func;

    std::vector<Particle> particles;  // +14; without any there is one picture at the function's own place

    uint32_t last = 0;                // +18: the ticks up to which they have been moved

    void runs(bool on) override;
    void drawn() override;
    void show(world::Picture&) const override;

private:
    uint32_t filled_ = 0;              // how often it was given particles
    std::vector<physics::V3> before_;  // where they were one step ago; empty: they have just come
    friend void give(world::Pack&, std::span<const Particle>);
    friend bool fill(world::Pack*, int, std::span<const Particle>);
};

// 0x1b3970: gives the sprite with this number of the pack's own these particles in place of its old ones and switches it on, with none off.
// False when there is no such sprite. The original also takes speeds alone: then each begins where it is after one step (inFlight)
bool fill(world::Pack* pack, int which, std::span<const Particle> particles);
// As the functions do it that write into the first sprite themselves: nothing is switched
void give(world::Pack& pack, std::span<const Particle> particles);
std::vector<Particle> inFlight(const world::World& world, std::span<const physics::V3> speeds);
// 0x1b3ab0: a pack from a batch at that place, upright, with particles for its first sprite; null when there is no such batch
world::Ref<world::Pack> burst(world::World& world, std::string_view batch, const physics::V3& place, std::span<const Particle> particles);

}  // namespace rerun::funcs
