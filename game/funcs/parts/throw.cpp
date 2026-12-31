#include "funcs/throw.h"
#include "physics/number.h"

#include <cmath>

namespace rerun::funcs {

using physics::f32;

void notifyLaunch(world::Pack& round) {
    const world::Ref<world::Command> command = new world::Command(round.world);
    round.receive(*command, {});
    command->slot = 9;
    round.receive(*command, {});
}

void throwWith(world::Pack& pack, const physics::Motion& speed, uint8_t priority) {
    const f32 own[6] = {speed.linear.x, speed.linear.y, speed.linear.z, speed.angular.x, speed.angular.y, speed.angular.z};
    pack.root().body->joint->steer(own, priority);
}

void holdStill(world::Pack& pack) {
    pack.setSpeed({});
    throwWith(pack, {}, 9);
}

physics::V3 lob(const world::World& world, world::Pack& pack, const physics::V3& at, float seconds) {
    const physics::V3 pull = world.gravity(), from = pack.root().place().position;
    const double felt = pack.root().body->body->gravity;
    const f32 square = static_cast<double>(seconds) * seconds;
    const double by = 1.0 / seconds;
    // Each of the three rounds in other places
    const f32 halfX = pull.x * felt * -0.5, wholeZ = pull.z * felt;
    const f32 fallX = halfX * square, fallY = pull.y * felt * -0.5 * square, fallZ = wholeZ * -0.5 * square;
    const f32 x = static_cast<double>(fallX) - from.x + at.x, z = static_cast<double>(fallZ) - from.z;
    const physics::V3 speed{x * by, (static_cast<double>(fallY) - from.y + at.y) * by, (static_cast<double>(z) + at.z) * by};
    throwWith(pack, {speed, pack.root().speed().angular}, 5);
    return speed;
}

float throwTo(const world::World& world, world::Pack& pack, const physics::V3& at, float speed, physics::Motion* motion) {
    const f32 pull = static_cast<double>(world.gravity().z) * pack.root().body->body->gravity;
    const physics::V3 from = pack.root().place().position;
    const double x = static_cast<double>(at.x) - from.x, y = static_cast<double>(at.y) - from.y;
    const f32 time = std::sqrt(x * x + y * y) / speed;
    physics::V3 way{x, y, 0};
    physics::normalize(way);
    const physics::Motion out{{way.x * static_cast<double>(speed), way.y * static_cast<double>(speed),
                               static_cast<double>(f32(at.z - from.z)) / time - static_cast<double>(pull) * time * 0.5},
                              {}};
    throwWith(pack, out, 5);
    if (motion) *motion = out;
    return time;
}

namespace {

// PS2 0x317570, HD 0x139bc0: the parabola through both places. -1, and nothing is thrown, where none leaves with that angle
float throwAtLater(const world::World& world, world::Pack& pack, const physics::V3& at, float angle) {
    const auto near = [&](float to) { return std::abs(angle - to) <= 0.001f; };
    if (angle <= 0.001f || std::abs(angle) >= 6.2821856f || near(1.5707964f) || near(2.0943952f)) return -1;
    physics::V3 way = at - pack.root().place().position;
    const float up = way.z.value();
    way.z = 0;
    const float length = static_cast<float>(std::sqrt(dot(way, way)));
    if (length <= 0.001f) return -1;
    way = way * (1.0 / length);
    const float sine = static_cast<float>(physics::sine(angle)), cosine = static_cast<float>(physics::cosine(angle));
    const float under = cosine * 2 * (sine * length - cosine * up);
    if (under < 0.001f) return -1;
    const float speed = std::sqrt(length * -(world.gravity().z.value() * pack.root().body->body->gravity) * length / under);
    const float along = cosine * speed, rise = sine * speed;
    throwWith(pack, {{way.x * along, way.y * along, rise}, {}}, 5);
    return along > 0.001f ? length / along : rise > 0.001f ? up / rise : 0;
}

}  // namespace

float throwAt(const world::World& world, world::Pack& pack, const physics::V3& at, float angle) {
    if (world.setup.rules.overdrive()) return throwAtLater(world, pack, at, angle);
    const physics::Pose& place = pack.root().place();
    if (angle == 0) {
        throwWith(pack, {physics::axisX(place.turn) * 50.0, {}}, 5);
        const double x = place.position.x - at.x, y = place.position.y - at.y;
        const f32 z = place.position.z - at.z;
        return static_cast<float>(std::sqrt(x * x + y * y + z * z) * 0.02f);
    }
    const f32 pull = static_cast<double>(world.gravity().z) * pack.root().body->body->gravity;
    const double x = static_cast<double>(at.x) - place.position.x, y = static_cast<double>(at.y) - place.position.y;
    const f32 up = at.z - place.position.z;
    const f32 cosine = physics::cosine(static_cast<double>(angle)), sine = physics::sine(static_cast<double>(angle)), length = std::sqrt(x * x + y * y);
    physics::V3 way{x, y, 0};
    physics::normalize(way);
    const double square = length * length * sine * sine * pull * -1.0 / (length * sine - up);
    f32 rise;
    if (square > 0) rise = std::sqrt(square);
    else if (square < 0) rise = -std::sqrt(-square);  // it cannot get there
    const f32 along = cosine / sine * std::abs(static_cast<double>(rise));
    throwWith(pack, {{way.x * along, way.y * along, rise}, {}}, 5);
    if (along > 0.001) return static_cast<float>(static_cast<double>(length) / along);
    return rise > 0.001 ? static_cast<float>(static_cast<double>(up) / rise) : 0;
}

}  // namespace rerun::funcs
