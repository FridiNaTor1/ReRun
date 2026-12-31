#include <algorithm>
#include <cmath>

#include "data/disc.h"
#include "funcs/chance.h"
#include "funcs/smoke_trail.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

namespace {

// 0x1e28f0: as physics::normalize, and how long it was
f32 unit(V3& v) {
    const double length = std::sqrt(static_cast<double>(v.z) * v.z + static_cast<double>(v.y) * v.y + static_cast<double>(v.x) * v.x);
    if (!(length > 0)) {
        v = {0, 0, 1};
        return 0;
    }
    v = v * (1.0 / length);
    return length;
}

float sizeOf(int i, float scale) {
    const float t = static_cast<float>(i) * 0.0625f, u = 1 - t;
    return (u * u * u * 0.4f + u * u * t * 3 * 0.4f + u * t * t * 3 * 0.4f) * scale;
}

}  // namespace

void SmokeTrailShared::load(world::Fields& f) { f("bubblePid", ball), f("kd", slows), f("scale", scale), f("stippleLevel", cover); }

void SmokeTrail::runs(bool on) {  // 0x5acf0
    if (!on || pack()->kind() == 7) return;
    if (world.setup.rules.overdrive()) {  // HD 0x8aa84
        clouded_ = worldPoint();
        if (first == -1) world.early.emplace_back(this), first = 0;
        return;
    }
    next = world.stepCount();
    if (!ball) {
        ball = world.makeBatch(static_cast<const SmokeTrailShared&>(*shared).ball);
        if (ball) ball->setPlace({});
    }
    if (ball && first == -1) world.early.emplace(world.early.begin(), this);
    first = count = 0;
}

// The first part of 0x5a570. It goes on by itself when its pack has gone, until the last puff has
bool SmokeTrail::early() {
    if (world.setup.rules.overdrive()) return clouds();
    for (int most = 8; most > 0 && static_cast<int32_t>(world.stepCount() - next) >= 0; most--) {
        update(next != world.stepCount());
        next++;
        if (count <= first) {
            first = -1, count = 0;
            return false;
        }
    }
    return true;
}

// HD 0x8ac80. The clouds live on by themselves.
bool SmokeTrail::clouds() {
    if (!acts() || !frame) {
        first = -1;
        return false;
    }
    const SmokeTrailShared& s = static_cast<const SmokeTrailShared&>(*shared);
    const auto* mesh = world.data().laterPictures().pack(s.ball);
    // The Xbox has one such pack, dwSmokeTrailer. The PS2's of that name has the same grey clouds at a quarter of the size.
    const double scale = pack()->shared->data.layout == pita::Layout::Xbox ? 0.25 : s.scale;
    if (mesh) world.bursts.trail(world, *frame, *mesh, worldPoint(), clouded_, scale);
    return true;
}

void SmokeTrail::update(bool leftOut) {  // 0x5a0a0
    const double step = world.stepLength();
    const f32 kept = 1.0 - step * static_cast<const SmokeTrailShared&>(*shared).slows;
    count = std::min(count + 1, kPuffs), made_++;
    for (int i = count - 1; i > first; i--) {
        Puff& p = puffs[static_cast<size_t>(i)];
        p = puffs[static_cast<size_t>(i - 1)];
        const double x = static_cast<double>(kept) * p.speed.x, y = static_cast<double>(kept) * p.speed.y;
        p.speed = {x, y, static_cast<double>(kept) * p.speed.z};
        V3& at = p.place.position;
        at = {static_cast<double>(f32(x * step)) + at.x, static_cast<double>(f32(y * step)) + at.y, p.speed.z * step + at.z};
    }
    if (!acts() || !frame) {
        first++;
        return;
    }
    Puff& p = puffs[0];
    p = {};
    if (leftOut) {
        p.none = true;
        return;
    }
    const V3& speed = frame->speed().linear;
    p.speed = {static_cast<double>(kept) * speed.x, static_cast<double>(kept) * speed.y, static_cast<double>(kept) * speed.z};
    p.place = {worldPoint(), frame->place().turn};
    const double back = step * 0.75;
    V3& at = p.place.position;
    at = {at.x - back * p.speed.x, static_cast<double>(at.y) - f32(back * p.speed.y), static_cast<double>(at.z) - f32(back * p.speed.z)};
    if (count > 1) {
        p.stretch = physics::rotateBack(p.place.turn, p.speed);
        const f32 fast = unit(p.stretch);
        const double by = std::sqrt(std::min(static_cast<double>(fast) * 0.041666668f, 1.5));
        p.stretch = {by * p.stretch.x, by * p.stretch.y, by * p.stretch.z};
    }
    for (int i = 0; i < 3; i++) p.speed[i] = aside(world.random) * 1.5 + p.speed[i];
}

void SmokeTrail::drop() {
    ball = nullptr;
    Func::drop();
}

void SmokeTrail::state(world::StateHash& h) const {
    Func::state(h);
    h.add(static_cast<int32_t>(count)), h.add(static_cast<int32_t>(first)), h.add(next);
    for (int i = std::max(first, 0); i < count; i++) {
        const Puff& p = puffs[static_cast<size_t>(i)];
        h.add(p.place), h.add(p.speed), h.add(p.stretch), h.add(p.none);
    }
}

// The rest of 0x5a570
void SmokeTrail::showEarly(world::Picture& picture) const {
    if (!ball || first < 0) return;
    const SmokeTrailShared& s = static_cast<const SmokeTrailShared&>(*shared);
    world::SeenBall seen;
    seen.maker = id, seen.ball = &ball->shared->data;
    seen.fifteen = s.cover, seen.middle = puffs[static_cast<size_t>(first)].place.position, seen.end = s.scale * 128, seen.outlined = true;
    const double step = world.stepLength();
    for (int i = first; i < count; i++) {
        const Puff& p = puffs[static_cast<size_t>(i)];
        if (p.none) continue;
        seen.number = made_ - static_cast<uint32_t>(i), seen.place = p.place, seen.size = sizeOf(i, s.scale);
        const V3& at = p.place.position;
        world::SeenBall::Stretch stretch{p.stretch, at, seen.size};
        if (i > 0) stretch.placeBefore = {at.x - step * p.speed.x, at.y - step * p.speed.y, at.z - step * p.speed.z}, stretch.sizeBefore = sizeOf(i - 1, s.scale);
        seen.stretch = stretch;
        picture.balls.push_back(seen);
    }
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dwSmokeTrail, rerun::funcs::SmokeTrailShared, rerun::funcs::SmokeTrail);
}
