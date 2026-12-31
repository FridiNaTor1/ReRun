#include "funcs/camera_shake.h"

#include "world/camera.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

struct Jolt final : world::Object {
    using Object::Object;
    world::Ref<world::Pack> pack;  // +8
    float until = 0;               // +18
    void state(world::StateHash& h) const override { h.add(pack), h.add(until); }
};

void step(world::World& world, world::Object* object, int) {  // 0x12bd60
    const auto& jolt = static_cast<Jolt&>(*object);
    if (world::Camera* camera = world.cameraOf(jolt.pack.get())) {
        const auto any = [&](double most) { return (static_cast<double>(world.random.next()) * 6.103702e-05f - 1.0) * most; };
        camera->speed.z = any(6) + camera->speed.z;
        for (size_t i = 0; i < 3; i++) camera->turning[i] = any(3) + camera->turning[i];
    }
    if (jolt.until <= world.time()) world.endEachStep(object);
}

}  // namespace

void joltCamera(world::Pack& pack) {
    world::World& world = pack.world;
    const world::Camera* camera = world.cameraOf(&pack);
    if (!camera || camera->orders()[3]) return;
    const world::Ref<Jolt> jolt = new Jolt(world);
    jolt->pack = &pack;
    jolt->until = static_cast<float>(static_cast<double>(world.time()) + 0.083333336f);
    world.eachStep({step, jolt.get(), 0});
}

}  // namespace rerun::funcs
