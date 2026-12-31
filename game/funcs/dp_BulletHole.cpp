#include "funcs/bullet_hole.h"

#include "funcs/chance.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {

using physics::f32;
using physics::V3;

void BulletHole::Shared::load(world::Fields& f) { f("m1_BulletHole", hole); }

physics::Pose restInPack(const physics::PackData& pack, size_t frame) {
    const auto own = [&](size_t i) { return physics::Pose{point(pack.frames[i].rest, pack.frames[i].jointOffset), pack.frames[i].rest.turn}; };
    physics::Pose out = own(frame);
    for (size_t i = pack.frames[frame].parent; i != physics::FrameData::kNoParent; i = pack.frames[i].parent) out = multiply(own(i), out);
    return out;
}

std::optional<MetPlace> meetAt(world::World& world, const world::Frame& hit, const V3& point, const V3& speed) {
    const world::Pack& on = *hit.pack;
    const pita::Mesh* mesh = on.shared->data.mesh;
    if (!mesh) return {};
    std::vector<physics::Pose> rest;
    for (size_t i = 0; i < on.body->body->frames.size(); i++) rest.push_back(restInPack(*on.body->body, i));

    // The way and its start, 4 before the point, in the pack
    V3 way = speed;
    normalize(way);
    const physics::Pose& root = on.root().place();
    V3 from = pointBack(root, point);
    const V3 d = rotateBack(root.turn, way);
    from = {from.x - d.x * 4.0, from.y - d.y * 4.0, from.z - f32(d.z * 4.0)};

    f32 best = 12.0;
    V3 met, normal;
    size_t which = 0;
    for (const pita::Triangle& triangle : mesh->triangles) {
        std::array<V3, 3> at;
        std::array<uint8_t, 3> of{};
        for (size_t i = 0; i < 3; i++) {
            const pita::Vertex& v = mesh->vertices[triangle.corner[i]];
            at[i] = v.position;
            of[i] = v.frame;
        }
        // As the first corner has it: 0 is the root, where the file's places are the pack's
        if (of[0])
            for (size_t i = 0; i < 3; i++) at[i] = physics::point(rest[of[i]], at[i]);
        const V3 &a = at[0], &b = at[1], &c = at[2];
        const V3 e1 = b - a, e2 = c - a, p = from - a;
        const V3 n = cross(e1, e2);
        const f32 above = p.x * n.x + n.z * p.z + n.y * p.y;
        const f32 against = -(d.x * n.x + n.y * d.y + n.z * d.z);
        if (above <= 0 || against <= 0 || against * best <= above) continue;
        const V3 e3 = c - b, q = from - b;
        if ((e1.z * p.x - p.z * e1.x) * d.y + (p.y * e1.x - e1.y * p.x) * d.z + (p.z * e1.y - p.y * e1.z) * d.x > 0) continue;
        if ((p.y * d.x - d.y * p.x) * e2.z + (d.z * p.x - p.z * d.x) * e2.y + (p.z * d.y - p.y * d.z) * e2.x > 0) continue;
        if ((q.z * e3.y - q.y * e3.z) * d.x + (e3.z * q.x - q.z * e3.x) * d.y + (q.y * e3.x - e3.y * q.x) * d.z > 0) continue;
        if (of[0] != of[1] || of[0] != of[2]) continue;  // it bends there
        best = above / against;
        const f32 y = d.y * best, z = d.z * best;
        met = {d.x * best + from.x, y + from.y, z + from.z};
        normal = n;
        which = of[0];
    }
    if (best >= 12.0) return {};

    MetPlace out{on.frames[which].get(), {}};
    V3 at = pointBack(rest[which], met);
    out.at.turn = physics::along(rotateBack(rest[which].turn, normal));
    const V3 up = axisX(out.at.turn);
    const double off = 0.05f;
    const f32 z = off * up.z;
    out.at.position = {off * up.x + at.x, off * up.y + at.y, z + at.z};
    turnAbout(out.at.turn, 0, f32(aside(world.random) * static_cast<double>(3.1415927f)));
    return out;
}

// No pack of the disc has it among those that get contacts: jh_Bullet and others ask it for the place
physics::Answer BulletHole::contact(const physics::Contact& c) {
    const world::Delivery from = deliveryOf(c);
    if (const auto place = holeAt(*from.from, from.place.position, pack()->rootPack()->root().speed().linear))
        if (const world::Ref<world::Pack> hole = world.makeBatch(static_cast<const Shared&>(*shared).hole)) {
            hole->setPlace(multiply(place->frame->place(), place->at));
            if (!place->frame->body->still) hole->attachLater(*place->frame, place->at);
            world.after(10, {[](world::World&, Object* made, int) {
                                 if (auto* it = static_cast<world::Pack*>(made); it->shallBeActive) it->detachLater(true);
                             },
                             hole.get(), 0});
        }
    pack()->rootPack()->setDamage(5);
    return physics::Answer::Stop;
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_BulletHole, rerun::funcs::BulletHole::Shared, rerun::funcs::BulletHole);
}
