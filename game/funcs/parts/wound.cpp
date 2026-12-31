#include "funcs/wound.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "data/disc.h"
#include "funcs/car.h"
#include "funcs/slice.h"
#include "funcs/marks.h"
#include "funcs/match_parts.h"
#include "funcs/pull.h"
#include "funcs/panels.h"
#include "physics/car.h"
#include "physics/constraints.h"
#include "physics/stunt.h"
#include "world/camera.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::V3;

namespace {

// HD 0x21c684. Round after each multiply-add. A double holds the full product of two floats.
float interpolate(float x, float first, float middle, float last) {
    const float low = std::min(2 * x, 1.0f), high = std::max(2 * x - 1, 0.0f);
    const float centre = middle * (low - high);
    const float left = static_cast<float>(static_cast<double>(first) * (1 - low) + centre);
    return static_cast<float>(static_cast<double>(last) * high + left);
}

}  // namespace

float eventDifficulty(match::Difficulty level, std::span<const int32_t> adjustments) {
    // 0x3202f4 to 0x3204bc. Local profiles have no adjustment yet. The recorded DS2 profiles had zero.
    int32_t least = adjustments.empty() ? 0 : 8;
    for (const int32_t value : adjustments) least = std::min(least, value);
    const float x = 0.5f + static_cast<float>(std::max(least, -8)) / 8;
    const float setting = interpolate(static_cast<float>(level) / 2, 0.25f, 0.65f, 0.8f);
    return setting * interpolate(x, 1.4f, 1, 0.5f) * 0.75f;
}

float vulnerability(const world::Pack& pack, const world::Pack* by) {
    if (pack.world.inhibitDamage || shielded(pack) || (by && pack.team && pack.team == by->team)) return 0;
    const float scale = pack.shared->damageScale * (pack.doubleDamage ? 2.0f : 1.0f) / 32;
    if (pack.kind() != 6) return scale;
    const float d = pack.world.eventDifficulty;
    return scale * (pack.player ? interpolate(d, 0.25f, 0.9f, 1.4f) : interpolate(d, 1.5f, 0.9f, 0.84f));
}

int creditedPoints(const world::Pack& by, int points) {
    if (const Car* car = carOf(by); car && (car->inStunt() || car->state() == physics::CarState::Spinout)) points *= 2;
    if (by.player) return points;
    return static_cast<int>(static_cast<float>(points) * interpolate(by.world.eventDifficulty, 1.25f, 1.55f, 2.10f));
}

namespace {

void release(world::World&, world::Object* object, int) {
    auto& pack = static_cast<world::Pack&>(*object);
    if (pack.active && pack.damage != 5) pack.setDamage(0);
}

bool woundAt(world::Pack& pack, const Blow& blow, const V3& at, float seconds = 0, const Blade& blade = {}, const Finish& finish = {}) {
    if (!pack.active || pack.damage == 5) return false;
    if (!pack.shared->brittle && pack.kind() != 6 && physics::isFixed(*pack.root().body)) return true;
    world::World& world = pack.world;
    const world::Ref<world::Pack> keep = &pack;
    const float amount = static_cast<float>(blow.amount);
    if (pack.kind() == 6) pack.struck();  // PS2 0x164150. Even an unowned hit interrupts firing (0x163ac0), and a repair
    if (amount < 0) {
        pack.life = std::min(1.0f, pack.life - amount);
        return true;
    }
    const bool protectedHit = world.inhibitDamage || shielded(pack);
    // It costs nothing then, but who has hit it last still counts (PS2 0x164150, HD 0x21c840)
    if (protectedHit && !blow.wreck && blow.at && shielded(pack)) world.bursts.star(world, *blow.at, 3, 0xff8000);  // HD 0x287600, PS2 0x1bee70
    const float before = pack.life;
    const float left = blow.wreck ? 0 : static_cast<float>(pack.life - static_cast<double>(amount) * vulnerability(pack, blow.by));
    pack.life = std::clamp(left, blow.keepAlive ? 1.0f / 4096 : 0.0f, 1.0f);
    const int points = protectedHit ? 0 : pack.life <= 0 && !blow.wreck ? 10 : blow.points;
    if (pack.life > 0) {
        if (pack.kind() == 6) panels(pack, at);
        pack.setDamage(seconds > 0 ? 2 : 1, blow.by, blow.weapon, points);
        if (pack.damage == 5) return false;
        if (pack.kind() == 6 && pack.life < before) world::flagHit(pack, before, points);
        if (seconds > 0) world.after(seconds, {release, &pack, 0});
        else pack.setDamage(0);
        world.shakePad(&pack, 0.0625f, 0.325f, 0.25f, 4);
        return true;
    }
    // Only after the hit has taken the last life. slice raises the wreck event and calls setDamage itself.
    if (blade.frame && pack.shared->cuttable && pack.shallBeActive && pack.shared->data.mesh &&
        world.data().hasBatch(blade.halves.empty() ? "dw_sliced_car0" : blade.halves)) {
        slice(pack, *blade.frame, blade.normal, blade.halves, blade.drag, blow.by, blow.weapon, points);
        world.shakePad(&pack, 0.75f, 1, 0.5f, 4);
        return false;
    }
    // 0x226fb0
    if (pack.kind() == 6) {
        if (!finish || !finish()) {
            if (auto* custom = dynamic_cast<CustomCar*>(pack.find("dp_CustomCar", false))) custom->crushed();
        }
    } else if (pack.shared->brittle > 1 && world.onAScreen(pack)) {
        world.raise({14, &pack, &pack.root(), {pack.root().place(), pack.root().speed(), nullptr, nullptr}, 0});
    }
    pack.setDamage(5, blow.by, blow.weapon, points);
    world.shakePad(&pack, 0.75f, 1, 0.5f, 4);
    return false;
}

// PS2 0x19fcb0. The shape springs back when the pull ends.
void recover(world::World& world, world::Object* object, int flat) {
    auto& pack = static_cast<world::Pack&>(*object);
    if (!pack.active) return;
    if (flat) pack.notes.remove<world::IsFlattened>();
    world.space->softBodies().bendAsData(*pack.root().body);
    world.raise({0x1a, &pack, &pack.root(), {pack.root().place(), pack.root().speed(), nullptr, nullptr}, 0});
}

// PS2 0x19fdc0. A glancing hit bends the two ends separately. A square hit drives the points towards a plane.
void dentAlong(physics::SoftBody& body, const V3& way, float strength) {
    const V3 half = body.shape->half;
    if (body.form().kind == physics::SoftForm::Curved && std::abs(way.x.value()) <= 0.875 && std::abs(way.y.value()) <= 0.875 &&
        std::abs(way.z.value()) <= 0.875) {
        const double size = half.x * (strength * 0.5);
        const double lift = (way.z + 0.25) * 1.5;
        std::array<V3, 3> by{};
        by[way.x < 0 ? 2 : 0] = {way.x * size, way.y * size, std::max(0.0, lift * size)};
        by[1] = {way.y * size * 0.5, way.y * size * -0.75, lift * size * -0.75};
        body.bendTo(by, 16, 0.5);
        return;
    }
    const V3 about = body.shape->centre + V3{way.x * half.x, way.y * half.y, -half.z};
    physics::SoftPoints to = body.shape->rest;
    for (V3& point : to.at) {
        const V3 offset = (point - about) * (1 + strength * 0.5);
        point = offset - way * (strength * dot(offset, way)) + about;
    }
    if (body.form().kind == physics::SoftForm::Curved) to.at[3] = to.at[3] * (std::abs(way.x.value()) > 0.875 ? 0.5 : 1.5);
    body.pullTo(to, 16, 0.5);
}

}  // namespace

void wreckEvent(world::Pack& pack, world::Pack* by) {
    pack.world.raise({0x13, by, &pack.root(), {pack.root().place(), {}, nullptr, nullptr}, 0});
}

bool wound(world::Pack& pack, const Blow& blow, const Finish& finish) {
    return woundAt(pack, blow, pack.root().place().position, 0, {}, finish);
}

void contactWound(world::Pack& pack, Blow blow, const physics::Pose& at) {
    blow.at = at;
    woundAt(pack, blow, at.position);
}

bool impact(world::Pack& pack, const Blow& blow, const V3& way, float strength, float seconds, const Finish& finish) {
    if (!pack.active) return false;
    const world::Ref<world::Pack> keep = &pack;
    world::World& world = pack.world;
    // PS2 0x19ff34, HD 0x26a828: the camera shakes only if it costs something, the pad always
    if (blow.amount > 0)
        if (auto* view = world.cameraOf(&pack)) view->shock();
    world.shakePad(&pack, 0, static_cast<float>(std::min((strength + blow.amount) * 0.5 + 0.25, 1.0) * 0.875), 0.25f, 5);
    const physics::Pose place{blow.at ? blow.at->position : pack.root().place().position, physics::bringZ(way)};
    if (shielded(pack)) {  // shown, and that is all: nobody gets the credit
        world.bursts.star(world, place, 3, 0xff8000);  // PS2 0x1bee70, HD 0x287600
        return true;
    }
    // Chips, a loose panel, a flash and a star, before it counts: PS2 0x1c7db0, HD 0x290628
    if (pack.damage != 5) world.raise({8, &pack, &pack.root(), {place, {}, nullptr, nullptr}, 0});
    if (!woundAt(pack, blow, pack.root().place().position, seconds, {}, finish)) return false;
    if (world.inhibitDamage) return true;
    auto& soft = pack.world.space->softBodies();
    physics::Frame& frame = *pack.root().body;
    physics::SoftBody* body = soft.bend(frame);
    if (!body) return true;
    const V3 local = rotateBack(frame.pose.turn, way);
    if (strength < 0.875f || seconds <= 0 || world::marked<IsShrunk>(pack.notes)) {
        dentAlong(*body, local, strength);
        return true;
    }

    // A hard blow compresses along the largest component. Only a vertical blow can press a car all the way down.
    const double x = std::abs(local.x.value()), y = std::abs(local.y.value()), z = std::abs(local.z.value());
    const int axis = x > y && x > z ? 0 : y > z ? 1 : 2;
    float size = 1 - strength;
    if (!pack.driven) size += (1 - size) * 0.25f;
    if (axis != 2) size += (1 - size) * 0.5f;
    const float other = 1.125f - size * 0.125f;
    V3 scale{other, other, other};
    scale[axis] = size;
    V3 about = body->shape->centre;
    about.z -= body->shape->half.z;
    soft.bendAsOne(frame);
    auto by = body->shape->growth(scale, about);
    if (axis == 2 && by.form.kind == physics::SoftForm::Curved) {
        if (local.x > 0.25) by.at[2].z *= 1.25;
        else if (local.x < -0.25) by.at[6].z *= 1.25;
        else by.at[3].z *= 1.375;
    }
    const bool flat = scale.z < 0.5;
    if (flat) pack.notes.get<world::IsFlattened>().on = true;
    pull(pack.world, *body, std::move(by), seconds, 0, 7, {recover, &pack, flat});
    if (Car* car = carOf(pack)) car->takeOver(seconds, 2, 0, 0.5f);  // half the engine's power until it is itself again: PS2 0x1c7710, HD 0x28fbd8
    return true;
}

bool slash(world::Pack& pack, const Blow& blow, const V3& at, const V3& into, double push, const world::Frame* from, const Blade& blade) {
    if (!pack.active || pack.damage == 5) return false;
    world::World& world = pack.world;
    const world::Ref<world::Pack> keep = &pack;
    V3 way = into;
    if (way.z < 0.03125) way.z = 0.03125, physics::normalize(way);
    if (world.onAScreen(at, 48)) {
        world.raise({1, blow.by, &pack.root(), {{at, physics::along(-way)}, {}, nullptr, nullptr}, 0});
        if (pack.driven) {
            world.shakePad(&pack, 0.8f, static_cast<float>((blow.amount * 0.75 + 0.25) * 0.8), 0.125f, 4);
            if (auto* view = world.cameraOf(&pack)) view->shock();
        }
    }
    Blow met = blow;
    met.at = {at, physics::bringZ(way)};
    if (!woundAt(pack, met, at, 0, blade)) return false;
    if (push > 0 && from) pushAhead(pack, at, way, push, *from);
    return true;
}

bool jolt(world::Pack& pack, const Blow& blow, const V3& at, std::optional<double> left, const Finish& finish) {
    if (pack.world.onAScreen(at, 64)) {
        if (left) {
            const double strength = *left * 2.0 + (pack.driven ? std::min(blow.amount, 1.0) : 0.0);
            pack.world.bursts.shock(pack.world, at, pack.root().speed().linear * 0.5, strength);
        }
        if (pack.driven) {
            pack.world.shakePad(&pack, 0.8f, 0.6f, 0.25f, 5);
            if (auto* view = pack.world.cameraOf(&pack)) view->shock();
        }
    }
    return woundAt(pack, blow, at, 0, {}, finish);
}

void pushAhead(world::Pack& pack, const V3& at, const V3& way, double faster, const world::Frame& from) {
    // PS2 0x1a8e50. Shorten and halve the lever on the striking frame as well as on the victim (0x1a8970).
    const auto& frame = *from.body;
    V3 arm = at - frame.pose.position;
    physics::shortenArm(frame, arm);
    const V3 speed = frame.speed.linear + cross(frame.speed.angular, arm * 0.5);
    physics::pushTo(*pack.root().body, at, way, faster + dot(speed, way));
}

}  // namespace rerun::funcs
