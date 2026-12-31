// A thing that looks at whoever sees it, and swells up when something makes it: the big smack over the log trap in JG1
#include "funcs/pull.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::funcs {
namespace {

struct SpriteShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    bool swells = false, faces = false;  // +34, +35
    float seconds = 0;                   // +38
    physics::V3 size;                    // +3c
    void load(world::Fields& f) override {
        f("m1_InflateOnSpawn", swells), f("m1_DoSprite", faces), f("m1_InflateTime", seconds), f("m1_InflateScale", size);
    }
};

class Sprite final : public world::Func {
public:
    using Func::Func;

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x93540
        if (message.kind == world::MessageKind::Spawned && data().swells && pack()->shallBeActive) {  // 0x93490
            physics::SoftBody& body = world.space->softBodies().force(*pack()->root().body);
            swing(body, data().seconds, 0.5f, 9);
            body.scale({0.1f, 0.1f, 0.1f});
            pullToSize(world, body, data().size, data().seconds, 2, 4);
        }
        Func::receive(message, delivery);
    }

    // The original turns the pack itself for each view (0x93630); see jh_ExplosionFx
    void drawn() override {
        if (data().faces) pack()->rootPack()->setPlace(pack()->rootPack()->root().place(), false);
    }
    void show(world::Picture& picture) const override {
        if (data().faces) picture.facing.push_back({pack()->rootPack()->id, 0, {}, 0});
    }

private:
    const SpriteShared& data() const { return static_cast<const SpriteShared&>(*shared); }
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_3dSprite, rerun::funcs::SpriteShared, rerun::funcs::Sprite);
}
