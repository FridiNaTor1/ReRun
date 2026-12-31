// SP2's mushrooms (0x8dd70, 0x8e0b0): whatever runs into one is thrown back, and its cap gives way.
#include <algorithm>
#include <cmath>

#include "funcs/car.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float fastest = 0;  // +38
    Ref<Object> hits;   // +3c
    void load(Fields& f) override {
        float scale = 0;  // +34: nothing reads it
        f("m1_reflectionScale", scale), f("m1_maxReflectSpeed", fastest), f("m1_SoundHit", hits);
    }
};

struct MushroomBumper final : Func {
    using Func::Func;
    V3 pushed;        // +14: in this step
    float heard = 0;  // +20

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(pushed), h.add(heard);
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind != MessageKind::Force) return Func::receive(message, delivery);
        const V3& by = static_cast<const Force&>(message).force;
        const double part = static_cast<double>(world.stepLength()) * 0.0078125;
        pushed = {part * by.x + pushed.x, f32(part * by.y) + pushed.y, f32(part * by.z) + pushed.z};
    }

    physics::Answer contact(const physics::Contact& c) override {
        constexpr uint8_t kWheel = 4;
        if (c.otherShape->byte(0x0f) & 0x11 || c.other->body->tag == kWheel) return physics::Answer::Go;
        Pack& other = *c.other->pack->owner->rootPack();
        if (other.kind() == 8) return physics::Answer::Go;
        V3 way(0, 0, 1);
        const bool later = world.setup.rules.overdrive();
        if (later && pack()->rootPack()->damage == 4) return physics::Answer::Go;  // frozen
        if (physics::pointBack(worldPlace(), c.middle).z <= 0) {
            way = {-c.normal.x, -c.normal.y, 0};
            physics::normalize(way);
        }
        physics::Frame& root = *other.root().body;
        const V3 speed = root.speed.linear;
        const double fast = way.z * speed.z + way.y * speed.y + way.x * speed.x;
        const double by = fast < -12.0 ? fast * -2.0 : fast <= 12.0 ? 12.0 - fast : 0.0;
        const f32 z = way.z * by;
        pushed = {pushed.x - way.x * by, pushed.y - way.y * by, static_cast<double>(pushed.z) - z};
        V3 to{way.x * by + speed.x, f32(way.y * by) + speed.y, static_cast<double>(z) + speed.z};
        if (to.z < 0) to.z = 0;
        physics::limitLength(to, static_cast<const Shared&>(*shared).fastest);
        const double force = static_cast<double>(physics::kStepRate) * physics::wholeBody(root).bundledMass;
        const f32 dy = to.y - speed.y, dz = to.z - speed.z;
        world.space->push(root, {{(static_cast<double>(to.x) - speed.x) * force, dy * force, dz * force}, {}});
        if (later) {  // HD 0x446d4, PS2 0x26b480
            funcs::impact(other, {.at = physics::Pose{c.otherPoint, physics::bringZ(c.normal)}}, -c.normal, 0.75f, 0);
            return physics::Answer::Stop;
        }
        using Control = physics::CarControl;
        if (funcs::Car* car = funcs::carOf(other)) car->takeOver(0.125f, 2, Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        return physics::Answer::Stop;
    }

    void step() override {  // 0x8e260
        if (static_cast<double>(pushed.z) * pushed.z + static_cast<double>(pushed.y) * pushed.y + static_cast<double>(pushed.x) * pushed.x == 0.0) return;
        give();
        pushed = {};
    }

private:
    void give() {
        const auto& caps = pack()->rootPack()->root().body->children;
        if (caps.empty()) return;
        physics::SoftBody& soft = world.space->softBodies().force(*caps.front());
        V3 way{pushed.x, pushed.y, 0};
        const f32 far = std::min(physics::normalizeLength(way) * 0.125, 2.0);
        way = rotateBack(caps.front()->pose.turn, way) * static_cast<double>(far);
        soft.bendTo({V3(), way * 0.125, way}, 16, 0.25);
        if (soft.priority <= 2) soft.priority = 2, soft.setSpring(4, 0);
        if (static_cast<double>(heard) + 0.25 >= world.time()) return;
        heard = world.time();
        if (const auto* one = dynamic_cast<const Resource*>(static_cast<const Shared&>(*shared).hits.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }
};

}  // namespace

RERUN_FUNC(dp_MushroomBumpers, Shared, MushroomBumper);

}  // namespace rerun::world
