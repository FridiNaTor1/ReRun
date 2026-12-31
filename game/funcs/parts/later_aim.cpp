#include "funcs/later_aim.h"

#include <cmath>

#include "funcs/car.h"
#include "funcs/driving.h"
#include "physics/constraints.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::V3;

void adjustAim(V3& way, const world::Pack& by, const world::Pack& at) {
    if (by.player || !at.player) return;
    const Car* driver = carOf(by);
    if (!driver) return;
    const float q = driving::assisted(by.world.eventDifficulty, driver->car.power.value());
    driving::correctAim(way, q, by.world.beat.count());
}

static Shot intercept(const world::Pack& by, const V3& from, const V3& own, const world::Pack& at, const V3& theirs, double speed) {
    const V3 middle = at.middle();
    V3 moves = theirs - own;
    physics::limitLength(moves, speed * 0.75);
    const V3 off = middle - from;
    const double perSpeed = 1.0 / (speed * speed), a = 1.0 - dot(moves, moves) * perSpeed, half = dot(off, moves) * 2.0 * perSpeed;
    const double b = half + std::sqrt(half * half + a * 4.0 * (dot(off, off) * perSpeed));
    Shot shot;
    if (b > 0) shot.seconds = b / (a * 2.0);
    V3 way = moves * shot.seconds + off;
    adjustAim(way, by, at);
    physics::normalize(way);
    shot.way = way;
    return shot;
}

Shot shotAt(const world::Pack& by, const V3& from, const V3& own, const world::Pack& at, double speed) {
    return intercept(by, from, own, at, physics::speedAt(*at.root().body, at.middle()), speed);
}

V3 throwAt(const world::Pack& by, const V3& from, const V3& own, const world::Pack& at, double speed) {
    return throwAt(by, from, own, at, physics::speedAt(*at.root().body, at.middle()), speed);
}

V3 throwAt(const world::Pack& by, const V3& from, const V3& own, const world::Pack& at, const V3& theirs, double speed) {
    const Shot shot = intercept(by, from, own, at, theirs, speed);
    return shot.way * speed - by.world.gravity() * (shot.seconds * 0.5);
}

V3 notFarFrom(const V3& ahead, const V3& way) {
    const double same = dot(ahead, way);
    if (same >= 0.866) return way;
    V3 aside = way - ahead * same;
    physics::normalize(aside);
    aside = aside + ahead * 1.732;
    physics::normalize(aside);
    return aside;
}

}  // namespace rerun::funcs
