#include "funcs/smoke.h"

#include "data/disc.h"
#include "funcs/chance.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void SmokeShared::load(world::Fields& f) { f("scale", scale), f("hasStalk", stalk), f("bubblePid", ball); }

void Smoke::receive(const world::Message& message, const world::Delivery& delivery) {
    if (message.kind == world::MessageKind::Spawned) begin(delivery);
    Func::receive(message, delivery);
}

void Smoke::begin(const world::Delivery& delivery) {  // 0x4e4e0
    const SmokeShared& s = static_cast<const SmokeShared&>(*shared);
    // PS2 0x29d180. The later smokeId has already been resolved to its bubble in pita/overdrive.cpp.
    if (world.setup.rules.overdrive()) {
        const auto& pictures = world.data().laterPictures();
        const auto* mesh = pictures.pack(s.ball);
        if (!mesh) return;
        // The flat Xbox cloud uses grey. The later emitter requests smokeId 0
        // (white). Match the emitter's layout even with a later mesh library.
        const bool flatGrey = pack()->shared->data.layout == pita::Layout::Xbox && !s.stalk && mesh == pictures.pack("dwBubble0");
        const auto* hd = flatGrey ? pictures.pack("dwBubble2") : mesh;
        world.bursts.explosion(world, frame->place().position, *mesh, hd, s.scale, s.stalk);
        return;
    }
    ball = world.makeBatch(s.ball);
    if (ball) ball->setPlace({});
    V3 middle = frame->place().position;
    // The cloud lies on the ground under it, or hangs in the air as if that were level
    physics::Axes axes{};
    axes[0] = {1, 0, 0}, axes[1] = {0, 1, 0}, axes[2] = {0, 0, 1};
    physics::Ray ray{{middle.x, middle.y, middle.z + 1.0}, {0, 0, -1}, 5};
    ray.meets = {false, false, false, true};
    physics::RayHit hit;
    const bool ground = world.space->ray(ray, hit);
    if (ground) middle = hit.point, axes[2] = hit.normal, physics::axesAboutZ(axes);
    if (delivery.from) {
        const V3& speed = delivery.from->speed().linear;
        axes[2] = {speed.x * 0.03125 + axes[2].x, speed.y * 0.03125 + axes[2].y, static_cast<double>(axes[2].z) + f32(speed.z * 0.03125)};
    }
    const double step = world.stepLength(), scale = s.scale;
    const bool stalk = s.stalk || !ground;
    const auto place = [&](Puff& p) {
        p.turning = physics::fromAxes(axes, p.turning), p.speed = physics::fromAxes(axes, p.speed);
        p.place = {{step * p.speed.x + middle.x, static_cast<double>(f32(step * p.speed.y)) + middle.y, static_cast<double>(f32(step * p.speed.z)) + middle.z}, {}};
    };
    const f32 wide = scale * 8.0, high = ground ? scale * 18.0 : 0.0, ring = scale * (stalk ? 3.0 : 4.0);
    for (size_t i = 0; i < kRing; i++) {
        Puff& p = puffs[i];
        const double angle = static_cast<double>(i) * 0.5235987902f;
        const double size = aside(world.random) * 0.125 + 1.0;
        p.size = size;
        const f32 x = physics::cosine(angle), y = physics::sine(angle);
        const double out = size * wide;
        p.speed = {x * out, y * out, static_cast<double>(high) * p.size};
        const double turning = (2.0 - p.size) * 5.0;
        p.turning = {-(y * turning), turning * x, 0};
        p.flat = false;
        place(p);
        p.size = static_cast<double>(ring) * p.size;
    }
    for (size_t i = 0; i < kPuffs - kRing; i++) {
        Puff& p = puffs[kRing + i];
        double angle = static_cast<double>(i) * 0.4487989545f;
        if (stalk) {
            const double size = world.random.next() * static_cast<double>(2.670369577e-05f);
            p.size = 0.125 + size;
            const double out = static_cast<double>(f32(scale + scale)) * size;
            const f32 x = physics::cosine(angle), y = physics::sine(angle);
            p.speed = {x * out, y * out, size * f32(scale * 18.0)};
            const double turning = (p.size + 0.75) * 5.0;
            p.turning = {-(y * turning), turning * x, 0};
            if (!ground) p.speed.z = p.speed.z * (i % 2 ? -0.75 : 0.75);
            p.flat = false;
            place(p);
            p.size = scale * p.size * 3.0;
        } else {
            angle = world.random.next() * static_cast<double>(1.068147776e-05f) + angle;
            const double size = aside(world.random) * 0.375 + 1.0;
            p.size = size;
            const double out = size * wide;
            const f32 x = physics::cosine(angle), y = physics::sine(angle);
            p.speed = {x * out, y * out, (aside(world.random) * 0.25 + 1.0) * p.size * f32(scale * 4.0)};
            const double turning = (2.0 - p.size) * -4.0;
            p.turning = {-(y * turning), turning * x, 0};
            p.flat = true;
            place(p);
            p.size = scale * p.size * 2.25;
        }
    }
}

void Smoke::runs(bool on) {  // 0x4ecb0
    if (!on) ball = nullptr;
}

void Smoke::drop() {
    ball = nullptr;
    Func::drop();
}

void Smoke::step() {  // 0x4e2d0
    if (world.setup.rules.overdrive()) return;
    const double step = world.stepLength();
    const f32 kept = 1.0 - step * 2.0, turnKept = 1.0 - step;
    for (size_t i = kPuffs; i-- > 0;) {
        Puff& p = puffs[i];
        const double x = static_cast<double>(kept) * p.speed.x, y = static_cast<double>(kept) * p.speed.y;
        p.speed = {x, y, static_cast<double>(kept) * p.speed.z};
        V3& at = p.place.position;
        at = {static_cast<double>(f32(step * x)) + at.x, y * step + at.y, p.speed.z * step + at.z};
        physics::turnBy(p.place.turn, {step * p.turning.x, step * p.turning.y, step * p.turning.z});
        p.turning = {static_cast<double>(turnKept) * p.turning.x, static_cast<double>(turnKept) * p.turning.y, static_cast<double>(turnKept) * p.turning.z};
    }
}

void Smoke::state(world::StateHash& h) const {
    Func::state(h);
    for (const Puff& p : puffs) h.add(p.place), h.add(p.size), h.add(p.speed), h.add(p.turning), h.add(p.flat);
}

// 0x4edb0, before anything else of the view
void Smoke::show(world::Picture& picture) const {
    if (!ball) return;
    const float gone = 1.0f - pack()->life, left = 1.0f - gone;
    const float sizes[2] = {gone * gone + 2 * left * gone + left * left * 0.0625f,
                            left * left * left * 0.25f - gone * gone * gone * 0.5f + 3 * left * left * gone - 1.5f * left * gone * gone};
    world::SeenBall seen;
    seen.pack = pack()->id, seen.maker = id, seen.ball = &ball->shared->data;
    seen.fifteen = left * left * 0.875f + 2 * left * gone * 0.875f;
    seen.middle = frame->place().position, seen.end = 196, seen.outlined = true;
    for (size_t i = kPuffs; i-- > 0;) {
        seen.size = sizes[puffs[i].flat] * puffs[i].size.value();
        if (!(seen.size > 0)) continue;
        seen.number = static_cast<uint32_t>(i), seen.place = puffs[i].place, seen.nearest = seen.size * 0.5f + 0.75f;
        picture.balls.push_back(seen);
    }
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwSmokeExplode, rerun::funcs::SmokeShared, rerun::funcs::Smoke);
}
