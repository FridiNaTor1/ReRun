#include "funcs/thrown.h"

#include "funcs/car.h"
#include "physics/space.h"

namespace rerun::funcs {

using physics::V3;

physics::Pose uprightPlace(const world::Pack& pack) {
    physics::Pose place = pack.root().place();
    if (const Car* car = carOf(*const_cast<world::Pack&>(pack).rootPack())) {
        const V3& ground = car->car.ground;
        if (ground.x * ground.x + ground.y * ground.y + ground.z * ground.z != 0) {
            const V3 up = axisZ(place.turn);
            if (ground.z * up.z + ground.y * up.y + up.x * ground.x > 0.75) place.turn = bringZThenX(ground, axisX(place.turn));
        }
    }
    return place;
}

}  // namespace rerun::funcs
