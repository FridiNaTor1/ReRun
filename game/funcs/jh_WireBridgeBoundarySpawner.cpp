// DS4's edge (0xd1330): hangs a wire (jh_WireBridge) between each telephone pole and the next one, by the numbers of the targets on them. They throw cars
// back to the nearest place on the paths of the pack's jh_PathController, and what falls beside them jh_LongFallSensor drops onto one of them.
#include <vector>

#include "funcs/arena.h"
#include "funcs/long_fall.h"
#include "funcs/path_controller.h"
#include "funcs/weapon.h"
#include "funcs/wire_bridge.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string wire;  // +34
    void load(Fields& f) override {
        bool talks = false;  // +3c
        f("m1_wireBridgePid", wire), f("m1_verbose", talks);
    }
};

struct BoundarySpawner final : Func {
    using Func::Func;
    int32_t group = 0;              // +18: of the poles
    V3 beside, aside;               // +1c, +28: from the path; up to so far away from that
    float seconds = 0, height = 0;  // +34, +38
    V3 cameraAt;                    // +3c
    Weak<PathController> paths;     // +50
    Weak<Pack> fall;                // +54

    void load(Fields& f) override {
        std::string unread;  // +14
        f("m0_pathPackName", unread), f("m0_telepoleGroupId", group), f("m0_baseTargetOffset", beside), f("m0_randomTargetOffset", aside);
        f("m0_launchTime", seconds), f("m0_arcHeight", height), f("m0_cameraOffset", cameraAt);
    }
    void drop() override { paths = nullptr, fall = nullptr, Func::drop(); }
    void runs(bool on) override {
        if (!on) paths = nullptr, fall = nullptr;
    }
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) world.after(0.5f, {[](World&, Object* self, int) { static_cast<BoundarySpawner*>(self)->begin(); }, this, 0});
        Func::receive(message, delivery);
    }

private:
    void begin() {  // 0xd1290
        if (packInactive) return;
        if (auto* one = dynamic_cast<PathController*>(pack()->find("jh_PathController", false))) paths = one, one->kind = 4;
        fall = nullptr;
        for (const Ref<Pack>& one : world.active)  // 0xd0ce0
            if (one->find("jh_LongFallSensor", false)) {
                fall = one.get();
                break;
            }
        // 0xd1060
        const std::vector<Pack*> poles = funcs::findTargets(world, group, -1);
        std::vector<V3> places(poles.size());
        for (Pack* pole : poles) {
            const auto number = static_cast<size_t>(funcs::targetNumbers(*pole)->second);
            if (number < places.size()) places[number] = pole->find("jh_DumbTarget", false)->worldPoint();
        }
        std::vector<Ref<Pack>> wires;
        for (size_t i = 0; i + 1 < places.size(); i++)
            if (Ref<Pack> wire = hang(places[i], places[i + 1])) wires.push_back(std::move(wire));
        // 0xd0bf0
        if (!paths) return;
        for (const Ref<Pack>& wire : wires) {
            auto* bridge = dynamic_cast<funcs::WireBridge*>(wire->find("jh_WireBridge", false));
            if (!bridge) continue;
            bridge->to = paths->nearest(wire->root().place().position).place.position + beside;
            bridge->aside = aside, bridge->cameraAt = cameraAt;
            bridge->glides = true, bridge->seconds = seconds, bridge->height = height, bridge->atCamera = true;
        }
    }

    Ref<Pack> hang(const V3& from, const V3& to) {  // 0xd0d50
        V3 way = to - from;
        const V3 middle{way.x * 0.5 + from.x, physics::f32(way.y * 0.5) + from.y, way.z * 0.5 + from.z};
        physics::normalize(way);
        const Ref<Pack> wire = funcs::throwBatch(world, static_cast<const Shared&>(*shared).wire, {middle, physics::bringXY(way, {0, 0, 1})}, {});
        if (!wire || !fall || !fall->active) return wire;
        if (auto* falls = dynamic_cast<LongFall*>(fall->find("jh_LongFallSensor", false))) falls->addTarget(middle);
        return wire;
    }
};

}  // namespace

RERUN_FUNC(jh_WireBridgeBoundarySpawner, Shared, BoundarySpawner);

}  // namespace rerun::world
