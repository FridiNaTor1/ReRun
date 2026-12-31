#include "funcs/slice.h"

#include <algorithm>

#include "funcs/panels.h"
#include "physics/cut.h"
#include "world/match_body.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;

// 0x1ba790: null when there is no such batch or nothing to touch is left on this side
world::Ref<world::Pack> half(world::Pack& victim, std::string_view into, const physics::Plane& plane, std::span<const physics::CutPart> parts,
                            std::span<const physics::Shape> shapes) {
    world::World& world = victim.world;
    if (!victim.shared->cuttable) return {};
    const world::Ref<world::Pack> made = world.makeBatch(into.empty() ? "dw_sliced_car0" : into);  // 0x281e60
    if (!made) return {};
    physics::Half cut = physics::halfOf(victim.shared->data, made->shared->data, plane, parts, shapes);
    const bool solid = cut.solid;
    world.reshape(*made, std::move(cut.pack));
    // Its middle is not turned as the victim is: a half begins where it would be had the victim stood straight (0x1ba64b)
    physics::Pose place = victim.root().place();
    V3 way = cut.middle;
    const double length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
    if (length > 0) {
        const double by = 1.0 / length;
        way = way * by;
        const f32 far = length;
        const f32 z = way.z * far;
        place.position = {place.position.x - way.x * far, place.position.y - way.y * far, static_cast<double>(place.position.z) - z};
    }
    made->setPlace(place);
    made->setSpeed(victim.root().speed());
    if (!solid) return {};
    made->activate();
    world.after(8, {[](world::World&, world::Object* object, int) {  // 0x1b8ca0
        if (auto* pack = static_cast<world::Pack*>(object); pack->active) pack->standAside(true);
    }, made.get(), 0});
    return made;
}

}  // namespace

world::Ref<world::Pack> wreckBody(world::Pack& car) {
    if (!car.shared->data.mesh) return {};
    // Keep every triangle and every shape in the same batch as a sliced half.
    return half(car, {}, {{}, 1}, panelsForCut(car), world::xboxCutShapes(car.shared->data));
}

void slice(world::Pack& victim, world::Frame& blade, const V3& normal, std::string_view into, float drag, world::Pack* damager, world::Object* weapon, int points) {
    if (!victim.active || !victim.shallBeActive) return;
    world::World& world = victim.world;
    const physics::Pose place = victim.root().place();
    physics::Plane plane{rotateBack(place.turn, normal), {}};
    const V3 at = pointBack(place, blade.place().position), &n = plane.normal;
    plane.way = std::clamp(f32(-(static_cast<double>(at.z) * n.z + static_cast<double>(at.y) * n.y + static_cast<double>(at.x) * n.x) * 0.25).value(), -0.5f, 0.5f);
    std::vector<physics::CutPart> parts;
    if (victim.kind() == 6 && victim.shared->data.layout != pita::Layout::Xbox) parts = panelsForCut(victim);
    const auto shapes = world::xboxCutShapes(victim.shared->data);
    std::array<world::Ref<world::Pack>, 2> halves;
    halves[0] = half(victim, into, plane, parts, shapes);
    halves[1] = half(victim, into, {-plane.normal, -static_cast<double>(plane.way)}, parts, shapes);

    for (size_t i = 0; i < 2; i++) {
        world::Pack* made = halves[i].get();
        if (!made) continue;
        const V3 &own = victim.root().speed().linear, &cut = blade.speed().linear, ahead = physics::axisX(blade.place().turn);
        const f32 dragged = static_cast<double>(cut.z) * drag;
        V3 speed{static_cast<double>(drag) * cut.x + own.x, static_cast<double>(drag) * cut.y + own.y, static_cast<double>(own.z) + dragged};
        speed = speed * 0.5;
        // Not slower than the blade, along the way that it looks
        const f32 least = (static_cast<double>(cut.z) * ahead.z + static_cast<double>(cut.y) * ahead.y + static_cast<double>(cut.x) * ahead.x) * drag + 1.0;
        const double along = static_cast<double>(speed.x) * ahead.x + static_cast<double>(speed.z) * ahead.z + static_cast<double>(speed.y) * ahead.y;
        double y = speed.y, z = speed.z;
        if (along < least) {
            const double more = least - along;
            const f32 moreY = ahead.y * more, moreZ = ahead.z * more;
            speed.x = ahead.x * more + speed.x;
            y += moreY, z += moreZ;
        }
        // Apart, up, and rolling to both sides
        const double side = i == 0 ? 6 : -6;
        const f32 apartY = normal.y * side, apartZ = normal.z * side;
        speed = {normal.x * side + speed.x, apartY + y, apartZ + (z + 6.0)};
        physics::Pose now = made->root().place();
        const f32 up = speed.z * 0.125;
        now.position = {speed.x * 0.125 + now.position.x, speed.y * 0.125 + now.position.y, static_cast<double>(up) + now.position.z};
        made->setPlace(now);
        made->setSpeed({speed, ahead * -side});
        world.space->ignore(*made->body, *blade.pack->rootPack()->body, 1.0);
    }
    if (halves[0] && halves[1]) world.space->ignore(*halves[0]->body, *halves[1]->body, 1.0);
    world::Pack* by = damager ? damager : blade.pack.get();
    world.raise({0x13, by, &victim.root(), {place, {}, nullptr, nullptr}, 0});  // 0x97310
    victim.setDamage(5, damager, weapon, points);
}

}  // namespace rerun::funcs
