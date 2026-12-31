// A cactus (0x614d0) leans away from what touches it, and the player's car goes through it
#include <algorithm>

#include "funcs/lean.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct CactusContact final : Func {
    using Func::Func;
    f32 last;   // +14: when it was touched
    V3 way;     // +18: where to, on the ground (z stays 0)

    physics::Answer contact(const physics::Contact& c) override {
        if (c.shape->byte(0x0e) != 4) return physics::Answer::Go;
        wake();
        const physics::Answer answer = c.other->pack->owner->rootPack()->driven ? physics::Answer::Ignore : physics::Answer::Go;
        const f32 now = world.time();
        if (last == now) return answer;
        if (now < last + 0.25) way = V3();
        physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
        if (!body) return answer;
        const physics::Pose& at = frame->place();
        const f32 half = body->shape->half.x, tall = half + half;
        if (c.speed >= 12.0 && last + 0.125 <= now) {
            way = {c.normal.x, c.normal.y, 0};
            normalizeFlat(way);
            lean(*body, at, static_cast<double>(physics::kStepRate) * c.speed * 0.0078125, tall);
        } else {
            const double twice = static_cast<double>(world.stepLength()) + static_cast<double>(world.stepLength());
            const f32 y = twice * c.normal.y;
            way = {twice * c.normal.x + way.x, y + way.y, 0};
            normalizeFlat(way);
            const V3& where = world.setup.rules.overdrive() ? c.otherPoint : c.middle;  // PS2 0x295f70
            const double x = static_cast<double>(where.x) - at.position.x, z = static_cast<double>(where.z) - at.position.z;
            const double along = (static_cast<double>(where.y) - at.position.y) * way.y + x * way.x + z * 0.0 + 2.0;
            const double far = std::max(std::min(along + along, static_cast<double>(tall)), 0.25);
            const V3 top = rotateBack(at.turn, {way.x * far, way.y * far, std::sqrt(tall * tall - far * far) - tall});
            swing(*body);
            body->bendTo({V3(), V3(top.x * 0.375, top.y * 0.375, top.z * 0.375), top}, 8, 0);
        }
        last = now;
        return answer;
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind != MessageKind::Force) return Func::receive(message, delivery);
        if (last == f32(world.time())) return;
        wake();
        physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
        if (!body) return;
        const V3& force = static_cast<const Force&>(message).force;
        way = {force.x, force.y, 0};
        const f32 strong = std::sqrt(way.y * way.y + way.x * way.x), half = body->shape->half.x;
        normalize(way);
        last = world.time();
        lean(*body, frame->place(), strong * frame->body->body->inverseMass * static_cast<double>(world.stepLength()), half + half);
    }

    void state(StateHash& hash) const override {
        Func::state(hash);
        hash.add(last.value()), hash.add(way.x.value()), hash.add(way.y.value());
    }

private:
    void wake() { world.space->wake(*frame->pack->rootPack()->body); }
    static void swing(physics::SoftBody& body) {
        if (body.priority > 7) return;
        body.priority = 7;
        body.setSpring(4, 0.125);
    }
    void lean(physics::SoftBody& body, const physics::Pose& at, double far, f32 tall) {
        funcs::leanOver(body, at, rotateBack(at.turn, way), std::min<double>(f32(tall * 0.75), far), tall, 24);
        swing(body);
    }
};

}  // namespace

RERUN_FUNC(dwCactusContact, SharedFunc, CactusContact);

}  // namespace rerun::world
