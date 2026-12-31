#include <algorithm>
#include <utility>

#include "funcs/match_parts.h"
#include "funcs/sprite.h"
#include "physics/space.h"
#include "world/behaviours.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

namespace {
// The texture (+34), how wide (+38) and how much longer (+3c, +40), the way they lie (+44: 0 upright, 1 any, 2 along their speed, 3 as long as it)
// and how far they may be seen beside their place (+48) belong to drawing, which reads them from the file
struct Shared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
};
}  // namespace

// The first part of 0x113300. The original does it when it draws the sprite, for all the time since it did so last, but no more than 180 steps; also
// for particles that it got after a time without any.
// Their time begins when the sprite begins to run (0x1b3820), so what is thrown moves on from the first picture after that.
void Sprite::runs(bool) { last = world.ticks(); }

void Sprite::drawn() {
    constexpr int kMost = 720, kTicksInStep = 4;
    if (particles.empty() || !frame || !frame->body) return;
    int left = static_cast<int>(world.ticks() - last);
    if (left <= 0) return;
    last = world.ticks();
    left = std::min(left, kMost);
    const physics::Frame& body = *frame->body;
    const f32 length = world.stepLength();
    const f32 drag = static_cast<double>(body.body->inverseMass) * body.body->damping * length;
    const f32 falls = static_cast<double>(length) * body.body->gravity;
    const V3 down = physics::rotateBack(body.pose.turn, world.gravity());
    const V3 pull(static_cast<double>(falls) * down.x, static_cast<double>(falls) * down.y, static_cast<double>(falls) * down.z);
    const f32 kept = 1.0 - drag / (static_cast<double>(drag) + 1.0);
    before_.resize(particles.size());
    for (; left > 0; left -= kTicksInStep)
        for (size_t i = 0; i < particles.size(); i++) {
            Particle& p = particles[i];
            before_[i] = p.at;
            // Of the three the original keeps only the height unrounded in between
            const f32 x = static_cast<double>(pull.x) + p.speed.x, y = static_cast<double>(pull.y) + p.speed.y;
            p.speed = V3(static_cast<double>(x) * kept, static_cast<double>(y) * kept, (static_cast<double>(pull.z) + p.speed.z) * kept);
            for (int k = 0; k < 3; k++) p.at[k] = static_cast<double>(length) * p.speed[k] + p.at[k];
        }
}

void Sprite::show(world::Picture& picture) const {
    if (!acts() || !frame || !frame->body) return;
    world::SeenSprite seen;
    seen.pack = pack()->id, seen.frame = shared->frame, seen.sprite = shared->data, seen.filled = filled_;
    if (particles.empty()) {
        const V3 speed = physics::rotateBack(frame->body->pose.turn, frame->body->speed.linear);
        seen.particles.push_back({shared->place.position, shared->place.position, speed});
    } else {
        for (size_t i = 0; i < particles.size(); i++)
            seen.particles.push_back({particles[i].at, i < before_.size() ? before_[i] : particles[i].at, particles[i].speed});
    }
    picture.sprites.push_back(std::move(seen));
}

bool fill(world::Pack* pack, int which, std::span<const Particle> particles) {
    if (!pack) return false;
    if (pack->world.onParticles) pack->world.onParticles(*pack, which, particles.data(), particles.size());
    for (const world::Ref<world::Func>& func : pack->funcs) {
        auto* sprite = dynamic_cast<Sprite*>(func.get());
        if (!sprite || --which >= 0) continue;
        sprite->particles.assign(particles.begin(), particles.end());
        sprite->before_.clear();
        sprite->filled_++;
        world::sendSwitch(*sprite, !particles.empty());
        return true;
    }
    return false;
}

void give(world::Pack& pack, std::span<const Particle> particles) {
    auto* sprite = dynamic_cast<Sprite*>(pack.find("rtf_sprite", false));
    if (!sprite) return;
    sprite->particles.assign(particles.begin(), particles.end());
    sprite->before_.clear();
    sprite->filled_++;
}

std::vector<Particle> inFlight(const world::World& world, std::span<const V3> speeds) {
    std::vector<Particle> out;
    for (const V3& speed : speeds) out.push_back({speed * static_cast<double>(world.stepLength()), speed});
    return out;
}

world::Ref<world::Pack> burst(world::World& world, std::string_view batch, const V3& place, std::span<const Particle> particles) {
    const world::Ref<world::Pack> made = world.makeBatch(batch);
    if (!made) return nullptr;
    fill(made.get(), 0, particles);
    made->setPlace({place, {}});
    made->activate();
    return made;
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(rtf_sprite, rerun::funcs::Shared, rerun::funcs::Sprite);
}
