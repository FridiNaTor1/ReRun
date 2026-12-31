#include "funcs/ice_cube.h"

#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/kill_commentary.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/pull.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void IceCube::Shared::load(world::Fields& f) {
    f("m1_impactForceThreshold", force), f("m1_ShatterSound", shatters), f("m1_CollidingSound", meets), f("m1_Puddles", puddles);
    f("m1_IceShard1", shards[0]), f("m1_IceShard2", shards[1]), f("m1_IceShard3", shards[2]), f("m1_IceShard4", shards[3]), f("m1_IceShard5", shards[4]);
    stepList = 1;  // 0xae1d3
}

void IceCube::hear(const world::Ref<world::Object>& sound) {
    if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, worldPoint(), {}});
}

void IceCube::drop() {
    Func::drop();
    holds = {}, ranInto_ = {};
}

// 0xae1e2: the text that tells of a kill
void IceCube::loaded() {
    if (auto* commentary = dynamic_cast<KillCommentary*>(pack()->find("dwKillCommentary"))) commentary->setLines({0x114});
}

// 0xae030
void IceCube::packActive(bool active) {
    if (active) return begin();
    ranInto_ = {};
    if (brittle_ && world.setup.rules.overdrive()) {  // PS2 0x268c80
        constexpr float kAside = 0x1.69fbe8p-1f;
        const V3 middle = worldPlace().position;
        for (const V3& out : {V3{kAside, 0, kAside}, V3{-kAside, 0, kAside}, V3{0, kAside, kAside}, V3{0, -kAside, kAside}}) splinters(middle, out);
    }
    if (!holds) return;
    holds->notes.remove<world::IsFrozen>();
    holds->notes.remove<world::CannotPickUp>();
    holds->notes.remove<world::CannotPickUpFlags>();
    holds->setDamage(0);
    holds = {};
}

void IceCube::begin() {
    if (begun_ || pack()->isRoot()) return;
    physics::SoftBody& body = world.space->softBodies().force(*frame->body);  // 0xadd00
    // PS2 0x2682f0
    const bool later = world.setup.rules.overdrive();
    if (body.priority <= 4) body.priority = 4, body.setSpring(4, later ? 0.25f : 1);
    const float room = later ? 1.625f : 1.3f;
    const V3 &half = around.half, &own = body.shape->half;
    const f32 wide = static_cast<double>(half.x) / own.x;
    const V3 size{wide * room, static_cast<double>(half.y) / own.y * room, static_cast<double>(half.z) / own.z * room};
    pullToSize(world, body, size, lasts, melts, 4, {[](world::World&, Object* self, int) { static_cast<IceCube*>(self)->melt(); }, this, 0});
    begun_ = true, brittle_ = false;
    world.after(0.25, {[](world::World&, Object* self, int) { static_cast<IceCube*>(self)->brittle_ = true; }, this, 0});  // 0xad910
}

void IceCube::melt() {
    if (packInactive) return;
    brittle_ = false;
    if (world.setup.rules.overdrive()) {  // PS2 0x268440, 0x2684f0
        world.after(0.25, {[](world::World&, Object* self, int) { static_cast<IceCube*>(self)->leave(); }, this, 0});
        world::sendSwitch(*this, 0);
        return;
    }
    physics::SoftBody& body = world.space->softBodies().force(*frame->body);
    if (body.priority <= 7) body.priority = 7, body.setSpring(2, 1);
    pullToSize(world, body, {1, 1, 0.1f}, melts, 0, 4, {[](world::World&, Object* self, int) { static_cast<IceCube*>(self)->leave(); }, this, 0});
    using physics::CarControl;
    if (Car* car = carOf(*pack()->rootPack()))
        car->takeOver(melts * 0.5, 2, CarControl::kStiff | CarControl::kDisableDriving | CarControl::kDisableStickiness | CarControl::kDisableFlightStabilizer);
    world::sendSwitch(*this, 0);
}

void IceCube::leave() {
    if (!packInactive) pack()->detachLater(true);
}

void IceCube::step() {
    if (!holds) return;
    holds->stopJoints();
    if (const physics::SoftBody* body = physics::SoftBodies::of(*holds->root().body); body && !body->keeps) return leave();
    if (!world.setup.rules.overdrive() || world.ticks() & 0x1f) return;
    // PS2 0x268530: nobody drives as long as the ice is there
    using physics::CarControl;
    if (Car* car = carOf(*holds)) car->takeOver(0.5, 2, CarControl::kDisableStickiness | CarControl::kSilent | CarControl::kNoMarks);
}

// 0xaf490
physics::Answer IceCube::contact(const physics::Contact& contact) {
    if (!begun_) return physics::Answer::Go;
    world::Pack& whom = *contact.other->owner->pack;
    world::Pack& top = *whom.rootPack();
    if (world.setup.rules.overdrive()) {
        // PS2 0x268b60: a contact only splinters it, and who is frozen inside (4: a sheep) does not feel it
        const bool sheep = pack()->rootPack()->kind() == 8;
        if (contact.speed > (sheep ? 4.0f : 16.0f) && splintersNext_ < world.time()) {
            splintersNext_ = static_cast<float>(world.time() + 0.25);
            splinters(contact.point, -contact.normal);
        }
        return sheep ? physics::Answer::Ignore : physics::Answer::Go;
    }
    hear(data().meets);
    if (top.kind() == 6) ranInto_ = &top;
    if (!brittle_ || !(whom.kind() == 9 || data().force < contact.speed)) return physics::Answer::Go;
    if (top.find("dp_weaponFreezeRay") || world::marked<world::DoesNotShatter>(whom.notes)) return physics::Answer::Go;
    shatter();
    return physics::Answer::Go;
}

void IceCube::burst() {
    hear(data().shatters);
    const physics::Pose from = worldPlace();
    const V3 axes[3] = {axisX(from.turn), axisY(from.turn), axisZ(from.turn)};
    const f32 far[3] = {static_cast<double>(around.half.x) + around.centre.x, static_cast<double>(around.half.y) + around.centre.y,
                        static_cast<double>(around.half.z) + around.centre.z};
    // From each side but the lower one 16 shards: that way out, and anywhere along the two others
    struct Side {
        int out;
        bool back;
        int first, second;
    };
    constexpr Side kSides[] = {{2, false, 0, 1}, {0, false, 2, 1}, {0, true, 2, 1}, {1, false, 2, 0}, {1, true, 2, 0}};
    for (const Side& side : kSides)
        for (int i = 0; i < 16; i++) {
            const world::Ref<world::Pack> shard = world.makeBatch(data().shards[world.random.next() % 5]);
            if (!shard) continue;
            const V3& out = axes[side.out];
            const f32 z = far[side.out] * out.z;
            const double way = side.back ? -1 : 1;
            physics::Pose at = from;
            at.position = {far[side.out] * out.x * way + at.position.x, far[side.out] * out.y * way + at.position.y, z * way + at.position.z};
            for (const int along : {side.first, side.second}) {
                const f32 by = aside(world.random);
                const V3& axis = axes[along];
                const f32 x = by * axis.x * far[along], up = by * axis.z;
                at.position = {static_cast<double>(x) + at.position.x, by * axis.y * far[along] + at.position.y, static_cast<double>(up) * far[along] + at.position.z};
            }
            V3 away = at.position - from.position, speed;
            if (side.out == 2) {
                normalize(away);
                speed = away * 5.0;
            } else {  // the others are not made even, and the original keeps this one difference exactly
                speed = {(static_cast<double>(at.position.x) - from.position.x) * 5, away.y * 5.0, away.z * 5.0};
            }
            shard->setSpeed({speed, cross(speed, world.up())});
            shard->setPlace(at);
            shard->activate();
        }
}

void IceCube::splinters(const V3& at, const V3& out) {
    if (const auto* sound = dynamic_cast<const world::Resource*>(data().shatters.get())) world.hear(*this, {&sound->data, at, {}});
    if (const pita::Pack* shard = world.meshOf(data().shards[0])) world.bursts.ice(world, at, out, *shard);
}

void IceCube::shatter() {
    burst();
    world::Pack& top = *pack()->rootPack();
    world.shakePad(&top, 0.5f, 0.9f, 0.25f, 10);
    Func* commentary = pack()->find("dwKillCommentary");
    if (top.kind() == 6) world.raise({0x13, nullptr, &top.root(), {top.root().place(), {}, nullptr, nullptr}, 0});  // 0x97310
    world::sendSwitch(*this, 0);
    if (!ranInto_) {
        if (commentary) top.setDamage(5, nullptr, commentary, 9);
    } else if (world::Pack* by = ranInto_->rootPack(); by->kind() != 6) {
        top.setDamage(5);
    } else if (commentary) {
        top.setDamage(5, by, commentary, 9);
    }
}

void IceCube::state(world::StateHash& h) const {
    Func::state(h);
    h.add(melts), h.add(lasts), h.add(around.centre), h.add(around.half), h.add(holds), h.add(begun_), h.add(brittle_), h.add(ranInto_);
    if (world.setup.rules.overdrive()) h.add(splintersNext_);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_IceCube, rerun::funcs::IceCube::Shared, rerun::funcs::IceCube);
}
