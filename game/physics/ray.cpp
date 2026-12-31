// What a ray meets first (0x19d690): a thin thread of a solid is drawn along it and grows shorter with each thing it meets.
#include "physics/nearest.h"
#include "physics/simulation.h"

namespace rerun::physics {
namespace {

constexpr double kNearer = 0.5;    // rayProbeLerp, 0x2b2b40
const Shape kNoShape;

// The part of the ray that is still looked at, by its middle
struct Thread {
    V3 middle, along;
    f32 half, thick;
    Solid solid;

    Thread(const V3& from, const V3& way, double length, f32 radius) : along(way), thick(radius) {  // 0x1e4310
        const double h = length * 0.5;
        half = h;
        middle.x = h * way.x + from.x;
        middle.y = double(half) * way.y + from.y;
        middle.z = double(half) * way.z + from.z;
        solid.shape = &kNoShape;
        solid.moves = true;
        solid.points.resize(2);
        draw();
    }

    void draw() {  // 0x19cfa0
        const double x = along.x * half, y = along.y * half;
        const f32 z = along.z * half;
        solid.points[0] = {middle.x - x, middle.y - y, middle.z - z};
        solid.points[1] = {x + middle.x, y + middle.y, z + middle.z};
        solid.margin = thick;
        solid.measure();
    }

    void shorten(double end) {  // 0x1e4490: it ends so far from its middle
        const f32 less = (half - end) * 0.5;
        const double by = less < 0.0 ? 0.0 : less < half ? double(less) : double(half);
        middle.x = middle.x - by * along.x;
        middle.y = middle.y - by * along.y;
        middle.z = middle.z - by * along.z;
        half = half - by;
    }

    void against(Solid& other, RayHit& hit);  // 0x19d020
    void closely(Solid& other, RayHit& hit);  // HD 0x27e770
};

void Thread::against(Solid& other, RayHit& hit) {
    if (!solid.meets(other) || other.shape->flags & Shape::kPlain) return;
    V3 normal = along;
    Nearest found;
    found.round = {};
    Nearness how = nearest(solid, other, normal, found);
    if (how == Nearness::Apart) return;
    V3 at = found.b;
    if (how == Nearness::Inside) {
        // It goes through: halved from its far end until it only touches
        solid.margin = 262144.0;
        V3 rest = solid.points[1] - solid.points[0];
        for (int i = 0; how == Nearness::Inside; i++) {
            if (i && (rest.y * rest.y + rest.z * rest.z + rest.x * rest.x < 0.015625 || i >= 64)) break;
            for (int k = 0; k < 3; k++) rest[k] = rest[k] * kNearer;
            solid.points[1] = {rest.x + solid.points[0].x, rest.y + solid.points[0].y, rest.z + solid.points[0].z};
            normal = along;
            how = nearest(solid, other, normal, found);
        }
        at = found.b;
        if (how == Nearness::Inside) {
            at = solid.points[0];
            normal = -along;
        }
    }
    normalize(normal);
    const V3& round = found.round;
    if (round.y * round.y + round.z * round.z + round.x * round.x != 0.0) {
        for (int k = 0; k < 3; k++) normal[k] = round[k] * 2.0 + normal[k];
        normalize(normal);
    }
    if (along.z * normal.z + along.y * normal.y + normal.x * along.x >= -0.5) normal = -along;
    const double x = at.x - middle.x, y = at.y - middle.y, z = at.z - middle.z;
    const f32 end = along.z * z + along.y * y + x * along.x - thick;
    if (half - end > 0.0 || hit.kind == RayHit::Nothing) {
        hit.kind = RayHit::Body;
        hit.frame = other.frame;
        hit.normal = normal;
        shorten(end);
        hit.way = double(half) + half;
        hit.point = {half * along.x + middle.x, along.y * half + middle.y, along.z * half + middle.z};
    }
    draw();
}

void Thread::closely(Solid& other, RayHit& hit) {
    if (!solid.meets(other) || other.shape->flags & Shape::kPlain) return;
    V3 normal = -along;
    Nearest found;
    Nearness how = nearestLater(solid, other, normal, found);
    if (how == Nearness::Apart) return;
    if (how == Nearness::Inside) {
        // It goes through: the end is looked for that only just touches
        const V3 from = solid.points[0], all = solid.points[1] - from;
        double part = 0.5, by = 0.5;
        for (int i = 0;; i++) {
            if (i > 24) return;
            solid.points[1] = from + all * part;
            normal = -along;
            how = nearestLater(solid, other, normal, found);
            if (how == Nearness::Touching) break;
            by *= 0.5;
            part += how == Nearness::Apart ? by : -by;
        }
    }
    normalize(normal);
    const V3 at = found.b + normal * other.margin;
    const double against = dot(along, normal);
    if (against >= 0) return;
    if (against >= -0.5) {
        normal = normal - along * ((against + 0.5) * 0.5);
        normalize(normal);
    }
    const double end = dot(along, at - middle) - thick;
    if (end + half < 0) return;
    if (half + (static_cast<int>(found.onFace) - static_cast<int>(hit.onFace)) * 0.125 > end || hit.kind == RayHit::Nothing) {
        hit.kind = RayHit::Body;
        hit.frame = other.frame;
        hit.onFace = found.onFace;
        hit.surface = at;  // HD 0x27ec44
        shorten(end);
        hit.way = double(half) + half;
        hit.point = middle + along * half;
        if (!hit.onFace) normal = normal - along, normalize(normal);
        hit.normal = normal;
    }
    draw();
}

}  // namespace

bool Simulation::ray(const Ray& ray, RayHit& hit) {
    hit = {};
    hit.way = ray.length;
    hit.point = ray.from;
    if (ray.floor) {  // the plane z = 0
        const f32 height = (double(ray.from.y) + ray.from.x) * 0.0 + ray.from.z;
        const double falls = (double(ray.along.y) + ray.along.x) * 0.0 + ray.along.z;
        const f32 fall = falls;
        if (-falls * ray.length > height && fall < 0.0) {
            hit.kind = RayHit::Floor;
            hit.way = -(height / fall);
            hit.point = {ray.along.x * hit.way + ray.from.x, ray.along.y * hit.way + ray.from.y, ray.along.z * hit.way + ray.from.z};
            hit.normal = {0, 0, 1};
            hit.onFace = ray.later;
        }
    }
    if (ray.later) hit.surface = hit.point;
    Thread thread(ray.from, ray.along, hit.way, ray.thick);
    const auto counts = [&](const Pack& pack) {
        return pack.extent.meets(thread.solid.extent) && ray.meets[pack.contactClass & 3] && &pack != ray.without &&
               (!ray.onlyFixed || pack.kind == 1 || pack.kind == 2);
    };
    const auto look = [&](Solid& solid) { ray.later ? thread.closely(solid, hit) : thread.against(solid, hit); };
    // Of what moves only a pack's own shapes, not of what hangs on it
    for (const Pack* pack : stepping_)
        if (counts(*pack))
            for (const auto& solid : pack->solids) look(*solid);
    ground_.meeting(thread.solid.extent, [&](Solid& solid) {
        const Pack* top = solid.frame->pack;
        while (!top->isRoot()) top = top->root().parent->pack;
        if (counts(*top)) look(solid);
    });
    return hit.kind != RayHit::Nothing;
}

}  // namespace rerun::physics
