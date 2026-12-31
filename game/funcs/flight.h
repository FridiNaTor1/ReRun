#pragma once
// What the weapons that let a car fly have in common (jh_FlightController, jh_Helicopter, jh_BroadsideController)
#include "physics/space.h"
#include "world/pack.h"

namespace rerun::funcs {

// How a thing with these axes is turned, about each axis of its own: first about z, then x, then y. All 0 when its y looks straight up or down. 0x10ba90
physics::V3 anglesOf(const physics::Axes& axes);

// 0x28c1c4 on a car that is still in the world: the computer's driver, and what else asks, takes it for flying
void setCanFly(world::Pack* car, bool on);

// 0x10c780: what else lets this car fly falls off
void dropOtherWings(world::Pack& car, const world::Pack& own);

// PS2 0x2e02e0: the wings that jh_Wings has put on a car for this glider leave smoke behind them, or no more
void smokeFromWings(world::Pack& glider, bool on);

// From what a trigger or a stick gives, -1 to 1: how much of the value for -1, for 0 and for 1 counts
struct Mixture {
    physics::f32 low, middle, high;
    explicit Mixture(float by) {
        if (by > 0) low = 0, middle = 1.0 - by, high = by;
        else if (by < 0) low = -by, middle = by + 1.0, high = 0;
        else low = 0, middle = 1, high = 0;
    }
    double of(double lowest, double between, double highest) const { return highest * high + between * middle + lowest * low; }
    double of(const physics::V3& of, double times = 1) const { return this->of(times * of.x, times * of.y, times * of.z); }
};

}  // namespace rerun::funcs
