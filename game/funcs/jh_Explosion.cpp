// An explosion: grows for a moment; whatever it touches meanwhile is pushed away, cars near its middle end and other things break
#include <array>
#include <cmath>
#include <utility>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/sight.h"
#include "funcs/points.h"
#include "funcs/wound.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

namespace {

// Later damageScoreId. HD 0x431c04, 0x431af4, 0x431d10 and the corresponding explosion packs.
struct Blast {
    float amount;
    int points;
    float impulse, outer, inner;
};
constexpr Blast blast(int score) {
    constexpr float grenade = 0x1.70a3d4p-1f;  // 0x3f3851ea
    switch (score) {
        case 2: return {0.76f, 6, 16, 12, 12};
        case 5: return {grenade, 4, 16, 12, 12};
        case 11: return {grenade, 6, 8, 10, 8};
        case 13: return {0.48f, 5, 15, 8, 8};
        case 26: return {0.88f, 6, 32, 40, 32};
        case 28: return {1.52f, 10, 32, 32, 32};
        case 29: return {1, 6, 16, 12, 10};
        case 33: return {grenade, 5, 16, 32, 32};
        case 42: return {grenade * 2, 15, 0, 15, 8};
        case 65: return {0, 0, 0, 8, 5};
        default: return {};
    }
}

}  // namespace

struct Explosion::Shared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    world::Ref<world::Object> sound;               // +34
    float force = 0, radius = 0, killRadius = 0;   // +3c, +40, +44
    bool upright = false;                          // +48
    float growTime = 1;                            // +4c
    int32_t pushScore = 0, killScore = 0;          // +50, +54
    V3 killRumble, pushRumble;                     // +58, +64: strong, weak, seconds
    bool needsSight = false;                       // +70: a car behind something is safe
    bool pushesOwner = true, killsOwner = true;    // +71, +72: the other way round there
    world::MessageList killedCar, hitGround;       // +74, +7c
    f32 radius2, killRadius2, perSecond;           // +84, +88, +8c
    void load(world::Fields& f) override {
        f("m1_explosionSound", sound);
        f("m1_force", force), f("m1_radius", radius), f("m1_killRadius", killRadius);
        f("m1_reorient", upright), f("m1_growTime", growTime);
        f("m1_forceScoreId", pushScore), f("m1_killScoreId", killScore);
        f("m1_killRumble", killRumble), f("m1_forceRumble", pushRumble);
        f("m1_doRayTrace", needsSight);
        bool safeFromForce = false, safeFromKill = false;
        f("m1_ownerImmuneToForce", safeFromForce), f("m1_ownerImmuneToKill", safeFromKill);
        pushesOwner = !safeFromForce, killsOwner = !safeFromKill;
        f("m1_killedCarMsgs", killedCar), f("m1_hitGroundMsgs", hitGround);
        if (world.setup.rules.overdrive()) {
            const Blast later = blast(killScore);
            if (later.outer > 0) {
                // The later packs run in the first list. They have no collision sensor.
                stepList = 1;
                contactOrder = 0;
                radius = later.outer;
                killRadius = later.inner;
                if (killScore == 26) upright = needsSight = false;
                if (killScore == 28) pushesOwner = false;
            }
        }
        radius2 = static_cast<double>(radius) * radius, killRadius2 = static_cast<double>(killRadius) * killRadius;
        perSecond = 1.0 / growTime;
    }
};

const Explosion::Shared& Explosion::data() const { return static_cast<const Shared&>(*shared); }
int Explosion::points() const { return world.setup.rules.overdrive() ? blast(data().killScore).points : pointsFor(data().killScore); }

void Explosion::drop() {
    by = nullptr, weapon = nullptr;
    Func::drop();
}

void Explosion::state(world::StateHash& h) const {
    Func::state(h);
    h.add(by), h.add(weapon), h.add(began_), h.add(hitGround_);
    h.add(static_cast<uint32_t>(hit_.size()));
    for (const auto& one : hit_) h.add(one);
}

// PS2 0x2ba920. Exploder activates the pack without sending Spawned.
void Explosion::packActive(bool active) {
    if (!world.setup.rules.overdrive() || !shared->stepList) return;
    if (!active) {
        by = nullptr;
        weapon = nullptr;
        return;
    }
    hitGround_ = false;
    hit_.clear();
    if (pack()->shared->data.layout != pita::Layout::Xbox) {
        auto& body = world.space->softBodies().force(*frame->body);
        if (body.priority <= 2) body.priority = 2, body.setSpring(6, 0);
        if (data().upright) pack()->setPlace({pack()->root().place().position, {}});
    }
    if (const auto* sound = dynamic_cast<const world::Resource*>(data().sound.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
}

// PS2 0x2b9f80. Query once, even if a car passes through the cloud later.
// Active roots are in simulation order. A hit can take a root out of the world.
void Explosion::step() {
    if (!world.setup.rules.overdrive()) return;
    auto& s = static_cast<Shared&>(*shared);
    // PS2 0x2b9f80 grows the later blast mesh every step. The damage query only runs once.
    if (pack()->shared->data.layout != pita::Layout::Xbox)
        world.space->softBodies().force(*frame->body).grow({s.radius, s.radius, s.radius});
    if (hitGround_) return;
    hitGround_ = true;
    const world::Delivery there{{frame->place().position, {}}, {}};
    world.send(s.hitGround, this, frame.get(), &there);
    const auto roots = world.active;
    for (const auto& target : roots) {
        if (!target->body->contactClass || target->body->solids.empty() || target == pack()) continue;
        hitLater(*target);
    }
}

void Explosion::receive(const world::Message& message, const world::Delivery& delivery) {  // 0x1046b0
    if (message.kind == world::MessageKind::Spawned && !shared->stepList) {
        const Shared& s = data();
        began_ = world.time();
        hitGround_ = false;
        if (s.upright) pack()->setPlace({pack()->root().place().position, {}});
        if (const auto* sound = dynamic_cast<const world::Resource*>(s.sound.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
    }
    Func::receive(message, delivery);
}

physics::Answer Explosion::contact(const physics::Contact& c) {  // 0x1046b0
    constexpr physics::Answer kDone = physics::Answer::Stop;  // nothing bounces off it
    const Shared& s = data();
    world::Pack& other = *c.other->owner->pack;
    world::Pack& root = *other.rootPack();
    if (world.setup.rules.overdrive() && blast(s.killScore).outer > 0) {
        hitLater(root);
        return kDone;
    }
    auto& lists = static_cast<Shared&>(*shared);
    if (!hitGround_ && other.kind() == 1 && !s.hitGround.empty()) {
        hitGround_ = true;
        physics::Ray ray{worldPoint(), -world.up(), s.radius};
        ray.meets = {false, false, false, true};
        ray.without = pack()->body.get();
        if (physics::RayHit hit; world.space->ray(ray, hit)) {
            const world::Delivery there{{hit.point, {}}, {}};
            world.send(lists.hitGround, this, frame.get(), &there);
        }
    }
    const V3 middle = worldPoint(), place = other.root().place().position;
    const double x = static_cast<double>(place.x) - middle.x, y = static_cast<double>(place.y) - middle.y;
    const f32 z = static_cast<double>(place.z) - middle.z;
    const f32 distance2 = x * x + y * y + z * z;
    double grown = (static_cast<double>(world.time()) - began_) * s.perSecond;
    grown = grown >= 1.0 ? 1.0 : grown <= 0.0 ? 0.0 : grown;
    if (s.radius2 * grown < distance2) return kDone;
    if (s.needsSight && other.kind() == 6 && !inSight(world, worldPoint(), other)) return kDone;
    if (&other == &root)
        if (auto* exploder = dynamic_cast<Exploder*>(other.find("jh_Exploder", false)); exploder && exploder->acts() && exploder->chains()) {
            exploder->explode();
            return kDone;
        }
    const bool near = distance2 <= s.killRadius2;
    if (root.kind() == 6 && near) {
        strike(root);
    } else if (root.kind() != 10 && root.shared->brittle && near) {
        root.hurt(root.root(), 1, by.get(), weapon.get(), root.root().place().position, c.normal);
    } else if (s.pushesOwner || &other != by.get()) {
        pushAway(other);
    }
    return kDone;
}

// HD 0xf5ec4–0xf62bc, PS2 0x2ba2b0. A pack is reached before the outer boundary.
// The inner boundary is inclusive, with full damage out to eight units and a quarter at the edge.
void Explosion::hitLater(world::Pack& target) {
    const Shared& s = data();
    const Blast hit = blast(s.killScore);
    if (!target.active || target.damage == 5) return;
    physics::Frame& root = *target.root().body;
    V3 way = root.pose.position - frame->place().position;
    const float square = static_cast<float>(dot(way, way));
    if (square >= s.radius2 || (!target.driven && !world.onAScreen(target))) return;
    for (const auto& seen : hit_)
        if (seen.get() == &target) return;
    hit_.emplace_back(&target);
    const world::Ref<world::Pack> keep = &target;
    const bool owner = by.get() == &target;
    normalize(way);
    if (square <= s.killRadius2 && (!owner || s.killsOwner)) {
        const float part = square <= 64 ? 1 : 1 - 0.75f * ((std::sqrt(square) - 8) / (s.killRadius - 8));
        if (target.driven) world.shakePad(&target, 0.5f, 0.75f, 0.25f, 4);
        if (world.onAScreen(target)) world.raise({4, by.get(), &target.root(), {{target.middle(), physics::along(way)}, {}, nullptr, nullptr}, 0});  // PS2 0x16e8d0
        if (!wound(target, {hit.amount * part, hit.points, by.get(), weapon.get()})) return;
    }
    if ((owner && !s.pushesOwner) || physics::isFixed(root)) return;
    if (target.kind() == 6) {
        physics::SoftBody& body = world.space->softBodies().force(root);
        const V3 local = rotateBack(root.pose.turn, way);
        const V3 half = body.shape->half;
        const V3 about = body.shape->centre + V3{local.x * half.x, local.y * half.y, -half.z};
        physics::SoftPoints to = body.shape->rest;
        for (V3& point : to.at) {
            const V3 offset = (point - about) * 1.5;
            point = offset - local * dot(offset, local) + about;
        }
        if (to.form.kind == physics::SoftForm::Curved) to.at[3] = to.at[3] * (std::abs(local.x.value()) > 0.875 ? 0.5 : 2);
        body.pullTo(to, 20, 0);
    }
    const double force = (hit.impulse * physics::kStepRate) / (root.body->inverseMass + 1.0 / 4096);
    const V3 push = way * force;
    world.space->push(root, {push, cross(push, V3{0, 0, 1})});
}

void Explosion::strike(world::Pack& car) {
    if (world.setup.rules.overdrive() && shared->stepList) return hitLater(car);
    const Shared& s = data();
    if (!s.killsOwner && &car == by.get()) {
        if (s.pushesOwner) pushAway(car);
        return;
    }
    const world::Delivery there{car.root().place(), {}};
    world.shakePad(&car, s.killRumble.x.value(), s.killRumble.y.value(), s.killRumble.z.value(), 8);
    world.send(static_cast<Shared&>(*shared).killedCar, this, &car.root(), &there);
    if (auto* custom = dynamic_cast<CustomCar*>(car.find("dp_CustomCar", false))) custom->crushed();
    car.setDamage(5, by.get(), weapon.get(), points());
}

void Explosion::pushAway(world::Pack& pack) {
    const Shared& s = data();
    V3 way = pack.root().place().position - worldPoint();
    normalize(way);
    if (pack.kind() == 6) {
        if (Car* car = carOf(pack)) {
            car->takeOver(0.1f, 2, 0x0d);  // 0x4f920
            const V3& ground = car->ground();
            if (ground.z * ground.z + ground.y * ground.y + ground.x * ground.x != 0) way.z = way.z + 0.5;  // 0x19f7d0
        }
        world.shakePad(&pack, s.pushRumble.x.value(), s.pushRumble.y.value(), s.pushRumble.z.value(), 8);
    }
    world.space->push(*pack.root().body, {{way.x * s.force, way.y * s.force, way.z * s.force}, {}});
    if (pack.kind() != 6) return;
    for (const auto& one : hit_)
        if (one.get() == &pack) return;
    pack.setDamage(1, by.get(), weapon.get(), pointsFor(s.pushScore));
    hit_.emplace_back(&pack);
    pack.setDamage(0, by.get(), weapon.get(), 0);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Explosion, rerun::funcs::Explosion::Shared, rerun::funcs::Explosion);
}
