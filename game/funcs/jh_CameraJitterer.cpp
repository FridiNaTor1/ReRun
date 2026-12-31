// Shakes the camera of who drives, or all that are near, again and again as long as it is on. A camera is where a player looks from, and steering
// goes by it: so this is part of the game
#include <algorithm>

#include "funcs/chance.h"
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::V3;

struct JitterShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float between = 0, most = 0;  // +34, +38
    V3 move, turn;                // +3c, +48
    bool random = false;          // +54: any part of them, to both sides
    bool all = false;             // +55
    float within = 0;             // +58
    int32_t signal = -1;          // +5c: 0 to 3, one of the pack's signals makes it weaker
    void load(world::Fields& f) override {
        f("m1_jitterRate", between), f("m1_maxOnTime", most);
        f("m1_cameraLinJitter", move), f("m1_cameraAngJitter", turn);
        f("m1_randomize", random), f("m1_allCameras", all), f("m1_allCameraDistance", within);
        f("m1_scalerInputSignalId", signal);
    }
};

class CameraJitterer final : public world::Func, public world::Jitterer {
public:
    using Func::Func;

    void runs(bool on) override {  // 0x109e50
        if (on) since_ = world.time();
    }
    void receive(const world::Message& message, const world::Delivery& delivery) override {
        if (message.kind == world::MessageKind::Spawned) world.after(world.stepLength(), {[](world::World&, Object* self, int) {  // 0x109d60
            auto& own = *static_cast<CameraJitterer*>(self);
            if (!own.packInactive) own.ready_ = true, own.last_ = 0;
        }, this, 0});
        Func::receive(message, delivery);
    }
    void step() override {  // 0x109da0
        if (!ready_) return;
        const double now = world.time();
        if (now - since_ > data().most) return world::sendSwitch(*this, 0);
        if (now - last_ < data().between) return;
        last_ = world.time();
        if (!data().all) {  // 0x10a230
            if (world::Camera* camera = world.cameraOf(pack()->rootPack())) jitter(*camera);
            return;
        }
        for (const world::Ref<world::Pack>& one : world.active) {  // 0x10a2c0
            world::Camera* camera = world.cameraOf(one->rootPack());
            if (!camera) continue;
            const V3 at = worldPoint(), &from = camera->place.position;
            const double x = static_cast<double>(at.x) - from.x, y = static_cast<double>(at.y) - from.y, z = static_cast<double>(at.z) - from.z;
            if (z * z + x * x + y * y < static_cast<double>(data().within) * data().within) jitter(*camera);
        }
    }
    void jitter(world::Camera& camera) override {  // 0x109f20
        double scale = 1;
        // Another number than those four makes the original take an address for the part, which is as good as nothing
        if (const int32_t s = data().signal; s >= 0) scale = s < 4 ? std::clamp(pack()->signals[static_cast<size_t>(s)], 0.0f, 1.0f) : 0;
        const auto part = [&](const V3& most) {
            return V3(scale * most.x, scale * most.y, scale * most.z);
        };
        V3 move = part(data().move), turn = part(data().turn);
        if (data().random)
            for (V3* v : {&move, &turn})
                for (int i = 0; i < 3; i++) (*v)[i] = aside(world.gestures()) * (*v)[i];
        camera.speed += rotate(camera.place.turn, move);
        camera.turning += rotate(camera.place.turn, turn);
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(last_), h.add(since_);
    }

private:
    const JitterShared& data() const { return static_cast<const JitterShared&>(*shared); }

    bool ready_ = false;            // +14
    float last_ = 0, since_ = 0;    // +18, +20
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_CameraJitterer, rerun::funcs::JitterShared, rerun::funcs::CameraJitterer);
}
