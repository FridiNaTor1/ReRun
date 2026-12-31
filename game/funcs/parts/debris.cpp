#include "funcs/debris.h"

#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/sprite.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::Pose;
using physics::Q4;
using physics::V3;

namespace {

// So far from `from` on the way that it goes; the original rounds two of the three products
Pose ahead(const Pose& from, const V3& speed, double seconds) {
    Pose out = from;
    const f32 y = speed.y * seconds, z = speed.z * seconds;
    out.position = {speed.x * seconds + from.position.x, y + from.position.y, z + from.position.z};
    return out;
}

void send(world::Pack& made, const Pose& place, const physics::Motion& speed) {
    made.setPlace(place);
    made.setSpeed(speed);
    made.activate();
}

}  // namespace

f32 sizeOfBreak(const world::Pack& pack, double most) {
    f32 size = 0.75f;
    for (const world::Ref<world::Frame>& frame : pack.frames) {
        const V3& half = boxOf(*frame).half;
        const double now = (half.x * half.x + half.y * half.y + half.z * half.z) * 0.75;
        if (now > size) size = now;
    }
    return std::min(std::sqrt(static_cast<double>(size)), most);
}

void puffs(world::World& world, const std::string& batch, int count, const Pose& from, f32 fast) {
    const f32 twoSteps = static_cast<double>(world.stepLength()) + world.stepLength(), most = fast * 4.0;
    if (world.behind >= 1.0f) return;
    if (world.behind > 0.375f) count >>= 1;
    for (; count > 0; count--) {
        const world::Ref<world::Pack> made = world.makeBatch(batch);
        if (!made) return;
        Q4 turn;
        turn.w = part(world.random);
        for (int i = 0; i < 3; i++) turn.axis(i) = aside(world.random);
        const double length = 1.0 / std::sqrt(turn.w * turn.w + turn.z * turn.z + turn.y * turn.y + turn.x * turn.x);  // 0x1dff50
        turn = {turn.w * length, turn.x * length, turn.y * length, turn.z * length};
        V3 speed;
        speed.x = aside(world.random) * most, speed.y = aside(world.random) * most, speed.z = part(world.random) * most;
        speed = rotate(from.turn, speed);
        send(*made, {ahead(from, speed, twoSteps).position, turn}, {speed, {}});
    }
}

void splinters(world::World& world, const std::string& batch, int count, const Pose& from, bool up) {
    for (; count > 0; count--) {
        const world::Ref<world::Pack> made = world.makeBatch(batch);
        if (!made) continue;
        physics::Motion speed;
        for (int i = 0; i < 3; i++) speed.angular[i] = aside(world.random) * 3.0;
        for (int i = 0; i < 2; i++) speed.linear[i] = aside(world.random) * 6.0;
        const double z = aside(world.random);
        speed.linear.z = up ? std::abs(z) * 6.0 : z;
        send(*made, ahead(from, speed.linear, 0.25), speed);
    }
}

void sparks(world::World& world, const std::string& batch, int count, const Pose& from, double fast, world::Random* dice) {
    const world::Ref<world::Pack> made = world.makeBatch(batch);
    if (!made) return;
    const double step = world.stepLength();
    if (!made->find("rtf_sprite", false)) return;
    std::vector<Particle> all;
    world::Random& random = dice ? *dice : world.random;
    for (; count > 0; count--) {
        const double x = aside(random) * fast, y = aside(random) * fast;
        const f32 z = aside(random) * fast;
        all.push_back({{x * step, y * step, z * step}, {x, y, z}});
    }
    give(*made, all);
    made->setPlace(from);
    made->activate();
}

void flash(world::World& world, const std::string& batch, const Pose& at, f32 size) {
    const world::Ref<world::Pack> made = world.makeBatch(batch);
    if (!made) return;
    made->setSignal(1, size.value());
    made->setPlace(at);
    made->activate();
}

}  // namespace rerun::funcs
