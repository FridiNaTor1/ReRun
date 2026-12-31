#include "funcs/flatten.h"

#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/marks.h"
#include "funcs/planner.h"
#include "funcs/pull.h"
#include "funcs/switches.h"
#include "funcs/slice.h"
#include "funcs/wound.h"
#include "pita/pack.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

constexpr f32 kThick = 0.375f;  // 0x280da4: the radius of the flat shape

// What a contact handler sees of it: no messages, type 0, flags 4
// Make it before any match can lend its memory to this permanent shape.
const pita::Object kFlatShape = [] {
    pita::Object out;
    out.values.push_back({"", 0x0c, std::vector<uint8_t>{0x16, 0, 0, physics::Shape::kManyPoints}});
    return out;
}();

void raise(world::Pack& pack, uint32_t event) {
    world::Frame& root = pack.root();
    pack.world.raise({event, &pack, &root, {root.place(), root.speed(), nullptr, nullptr}, 0});
}

// 0x1a46a0
void again(world::World& world, world::Object* object, int) {
    auto& pack = static_cast<world::Pack&>(*object);
    if (!pack.active) return;
    if (world::marked<world::IsFlattened>(pack.notes)) {
        world.space->restore(*pack.root().body);
        world.space->softBodies().bendAsData(*pack.root().body);
    }
    pack.notes.remove<world::IsFlattened>();
    pack.setPlace(pack.root().place());
}

// 0x1a4770
void swell(world::World& world, world::Object* object, int) {
    auto& pack = static_cast<world::Pack&>(*object);
    if (!pack.active) return;
    if (world::marked<world::IsFlattened>(pack.notes)) {
        throwUpright(pack.root(), true);
        raise(pack, 0x1b);
    }
    world.after(0.675f, {again, &pack, 0});
    pack.setDamage(0);
    world.space->wake(*pack.rootPack()->body);
}

// 0x1a2f70
void out(world::World&, world::Object* object, int) {
    auto& pack = static_cast<world::Pack&>(*object);
    if (!pack.active) return;
    raise(pack, 0x1a);
    pack.setDamage(0);
}

}  // namespace

bool dent(world::Pack& pack, const V3& from, float seconds, world::Pack* by, world::Object* cause, int points) {
    if (shielded(pack)) return false;
    world::World& world = pack.world;
    world::Frame& root = pack.root();
    physics::SoftBody* body = world.space->softBodies().bend(*root.body);
    if (!body) return false;
    if (world::marked<world::IsFlattened>(pack.notes) || world::marked<IsShrunk>(pack.notes)) {
        if (points) pack.setDamage(1, by, cause, points), pack.setDamage(0);
        return false;
    }
    raise(pack, 0x18);
    // Points 0 to 2 are its back, 4 to 6 its front, each the right, the left and the upper one; 3 is above its middle
    const V3 at = pointBack(root.place(), from);
    const V3 half = body->shape->half;
    physics::SoftPoints way{{0, physics::SoftForm::Curved}, std::vector<V3>(7)};
    std::vector<V3>& p = way.at;
    const size_t end = at.x > 0 ? 4 : 0, side = at.y > 0 ? 1 : 0;
    const double x = std::abs(at.x.value()), y = std::abs(at.y.value());
    float strong = 0.5f, weak = 0.5f;
    if (x >= y) {
        const double in = (end ? -0.5 : 0.5) * half.x;
        p[end].x = p[end].x + in, p[end + 1].x = p[end + 1].x + in, p[end + 2].x = p[end + 2].x + in;
        p[end + 2].z = p[end + 2].z + half.z;
        p[3].z = p[3].z + half.z * 0.5;
    } else if (x * 1.675f <= y) {
        strong = side ? 0.75f : 0, weak = side ? 0 : 0.75f;
        const double in = (side ? -0.25 : 0.25) * half.y, up = half.z * 0.375, along = half.x * 0.125;
        p[3].y = p[3].y + in;
        p[2].y = p[2].y + in * 0.75, p[6].y = p[6].y + in * 0.75;
        p[3].z = p[3].z + half.z * 0.25;
        p[2].y = p[2].y + up, p[6].y = p[6].y + up;  // to the left, not up: as the original has it
        p[4 + side].x = p[4 + side].x - along, p[side].x = p[side].x + along;
        p[4 + side].y = p[4 + side].y + in, p[side].y = p[side].y + in;
    } else {
        strong = side ? 0.675f : 0.375f, weak = side ? 0.375f : 0.675f;
        const double in = end ? -0.25 : 0.25;
        p[end + side].x = p[end + side].x + in * 1.5 * half.x;
        p[end + side].y = p[end + side].y + half.y * (side ? -0.125 : 0.125);
        p[end + 2].x = p[end + 2].x + half.x * in;
        p[end + 2].z = p[end + 2].z + half.z * 0.5;
        p[3].z = p[3].z + half.z * 0.25;
    }
    world.shakePad(&pack, strong, weak, 0.21f, 8);
    pull(world, *body, way, seconds, 0.5f, 5, {out, &pack, 0});
    pack.setDamage(2, by, cause, points);
    return true;
}

static bool press(world::Pack& pack, const V3& way, float seconds, world::Pack* by, world::Object* cause, int points, bool wreck) {
    if (!pack.driven && !wreck) return false;
    world::World& world = pack.world;
    world::Frame& root = pack.root();
    auto& soft = world.space->softBodies();
    physics::SoftBody* body = wreck ? &soft.force(*root.body) : soft.bend(*root.body);
    if (!body || world::marked<world::IsFlattened>(pack.notes)) return false;
    pack.notes.get<world::IsFlattened>().on = true;

    const double x = std::abs(way.x.value()) * 0.75, y = std::abs(way.y.value()) * 0.75, z = std::abs(way.z.value());
    const int axis = z > y && z > x ? 2 : x < y ? 1 : 0;
    world.space->softBodies().bendAsOne(*root.body);

    // Its shapes make room for one flat rectangle through its middle, or, if it is made flat on its wheels, a little higher
    const int one = (axis + 1) % 3, two = (axis + 2) % 3;
    const physics::Box& box = boxOf(root);
    V3 middle = box.centre, a, b, higher;
    a[one] = static_cast<double>(box.half[one]) - kThick;
    b[two] = static_cast<double>(box.half[two]) - kThick;
    if (axis == 2) higher = world.up() * (kThick - 0.25);
    f32 part = 1.0f / 12;
    if (const physics::JointKind kind = physics::jointOf(*root.body).kind(); kind != physics::JointKind::Free && kind != physics::JointKind::FreePoint) {
        part = 0.25f;  // it stands on something
        middle.z = static_cast<double>(body->shape->centre.z) - body->shape->half.z;
    }
    physics::Shape flat;
    flat.source = &kFlatShape;
    flat.kind = physics::ShapeKind::Hull;
    flat.radius = kThick;
    flat.material = 0x16;
    flat.flags = physics::Shape::kManyPoints;
    flat.points = {middle - a - b + higher, middle + a + b + higher, middle - a + b + higher, middle + a - b + higher};
    world.space->reshape(*root.body, {flat});

    if (wreck) {
        body->scale({1, 1, part});
        raise(pack, 0x19);
        return true;
    }
    // A pack may have something of its own to do instead
    const auto slot = static_cast<uint8_t>(0x17 - axis);
    if (std::any_of(pack.funcs.begin(), pack.funcs.end(), [&](const auto& func) { return func->slot == slot; })) {
        switchSlot(pack, slot, true);
        world.after(seconds, {swell, &pack, 0});
    } else {
        V3 size{1, 1, 1};
        size[axis] = part;
        if (body->priority <= 7) body->priority = 7, body->setSpring(8, 1);
        body->scale(size);
        pull(world, *body, body->shape->growth(size, middle), seconds, 0.5, 7, {swell, &pack, 0});
    }
    if (Car* car = carOf(pack)) car->takeOver(seconds, 2, 0x0f);
    raise(pack, 0x19);
    pack.setDamage(3, by, cause, points);
    return true;
}

bool flatten(world::Pack& pack, const V3& way, float seconds, world::Pack* by, world::Object* cause, int points) {
    return press(pack, way, seconds, by, cause, points, false);
}

world::Ref<world::Pack> flattenWreck(world::Pack& victim, world::Pack& by) {
    const auto wreck = wreckBody(victim);
    if (!wreck) return {};
    wreckEvent(victim, &by);
    press(*wreck, {0, 0, -1}, 0, nullptr, nullptr, 0, true);
    return wreck;
}

}  // namespace rerun::funcs
