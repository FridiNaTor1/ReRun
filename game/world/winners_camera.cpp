#include "world/winners_camera.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "physics/joints.h"
#include "sim_rate.h"
#include "world/world.h"

namespace rerun::world {

using physics::f32;
using physics::V3;

WinnersCamera::WinnersCamera(const World& world, const WinController::Scene& scene, std::optional<size_t> from) : world_(world), scene_(scene) {
    if (world.cameras.empty()) return;
    const Camera& last = from && *from < world.cameras.size() ? *world.cameras[*from] : *world.cameras.back();
    lookAt_ = last.lookAt, speed_ = last.speed, place_ = last.place, before_ = last.before, jumps_ = last.jumps;
}

void WinnersCamera::step(float seconds, bool atTable) {
    before_ = place_;
    if (!scene_.shown) return;
    if (world_.setup.rules.overdrive() && planned_ != scene_.shown.get()) {
        planned_ = scene_.shown.get();
        if (flightBlocked(seconds, atTable)) return cut(seconds, atTable);
    }
    move(seconds, atTable);
}

namespace {

// What is drawn of the arena's fixed things: a triangle from its front, a face of the outline, black, from its back (Scene::outlineOf)
struct Side {
    V3 corner, one, two, out;
    bool ofOutline;
};

// Those of one thing, with a ball round them
struct Drawn {
    std::vector<Side> sides;
    V3 middle;
    double radius = 0;

    bool near(const V3& from, const V3& way) const {
        const V3 to = middle - from;
        const double part = std::clamp(physics::dot(to, way) / std::max(physics::squared(way), 1e-12), 0.0, 1.0);
        return physics::squared(to - way * part) <= radius * radius;
    }
};

void sidesOf(const Pack& pack, std::vector<Drawn>& things) {
    for (const auto& child : pack.children) sidesOf(*child, things);
    if (pack.hidden || !pack.body || !pack.body->still || !pack.shared->data.mesh) return;
    const pita::Mesh& mesh = *pack.shared->data.mesh;
    std::vector<V3> places;
    for (const pita::Vertex& vertex : mesh.vertices) places.push_back(physics::point(pack.body->frames.at(vertex.frame)->pose, vertex.position));
    if (places.empty()) return;
    Drawn& thing = things.emplace_back();
    V3 least = places.front(), most = least;
    for (const V3& place : places)
        for (int i = 0; i < 3; i++) least[i] = std::min(least[i], place[i]), most[i] = std::max(most[i], place[i]);
    thing.middle = (least + most) * 0.5, thing.radius = std::sqrt(physics::squared(most - thing.middle)) + 0.01;
    const auto add = [&](const std::vector<V3>& of, const auto& corners, bool ofOutline) {
        const V3 &a = of.at(corners[0]), one = of.at(corners[1]) - a, two = of.at(corners[2]) - a;
        thing.sides.push_back({a, one, two, physics::cross(one, two), ofOutline});
    };
    for (const pita::Triangle& triangle : mesh.triangles) add(places, triangle.corner, false);
    if (mesh.flags & pita::Mesh::kNoOutline) return;
    const pita::MeshOutline& outline = mesh.outlines[1];
    std::vector<V3> edges;
    for (size_t frame = 0; frame < outline.frameCounts.size(); frame++)
        for (uint32_t i = 0; i < outline.frameCounts[frame]; i++) edges.push_back(physics::point(pack.body->frames.at(frame)->pose, outline.positions.at(edges.size())));
    for (const pita::OutlineEdge& face : outline.faces) add(edges, face.index, true);
}

struct Meeting {
    double against = 0;  // over 0 the drawn side, under 0 the other one, 0 none
    double at = 0;       // part of the way
};

Meeting meets(const Side& side, const V3& from, const V3& way) {
    const double against = -physics::dot(way, side.out);
    if (against == 0) return {};
    const V3 to = from - side.corner;
    const double at = physics::dot(to, side.out) / against;
    if (at < 0 || at >= 1) return {};
    const V3 across = physics::cross(to, way);
    const double u = physics::dot(side.two, across) / against, v = -physics::dot(side.one, across) / against;
    if (u < 0 || v < 0 || u + v > 1) return {};
    return {against, at};
}

// What a way goes through last: 1 a side that is drawn, so it is behind it now, -1 one from behind, 0 nothing, or both sides of a sheet
int through(const std::vector<Drawn>& things, const V3& from, const V3& way) {
    constexpr double kSheet = 0.01;
    const double length = std::sqrt(physics::squared(way));
    double last = -1;
    int in = 0, out = 0;
    for (const Drawn& thing : things) if (thing.near(from, way)) for (const Side& side : thing.sides) {
        const Meeting met = side.ofOutline ? Meeting{} : meets(side, from, way);
        if (met.against == 0 || (last - met.at) * length > kSheet) continue;
        if ((met.at - last) * length > kSheet) last = met.at, in = out = 0;
        (met.against > 0 ? in : out)++;
    }
    return (in > 0) - (out > 0);
}

// Whether most of the picture is black. Nine looks over it. In the open one may well meet nothing: the sky; behind a side that is black, too
bool dark(const std::vector<Drawn>& things, const V3& from, const V3& lookAt, bool behind) {
    constexpr double kFar = 1000, kBeside = 0.4, kAbove = 0.25;
    V3 ahead = lookAt - from;
    physics::normalize(ahead);
    V3 left = physics::cross({0, 0, 1}, ahead);
    physics::normalize(left);
    const V3 up = physics::cross(ahead, left);
    int black = 0;
    for (int look = 0; look < 9; look++) {
        const V3 way = (ahead + left * ((look % 3 - 1) * kBeside) + up * ((look / 3 - 1) * kAbove)) * kFar;
        double nearest = 1;
        bool lit = !behind;
        for (const Drawn& thing : things) if (thing.near(from, way * nearest)) for (const Side& side : thing.sides) {
            const Meeting met = meets(side, from, way);
            if (met.against == 0 || met.at >= nearest || (met.against < 0) != side.ofOutline) continue;
            nearest = met.at, lit = !side.ofOutline;
        }
        black += !lit;
    }
    return black > 4;
}

}  // namespace

// The match stands still, so the flight is known beforehand
bool WinnersCamera::flightBlocked(float seconds, bool atTable) const {
    constexpr int kFlight = 3 * kStepsPerSecond, kBlack = 2;  // a thin wall is passed within a picture
    std::vector<Drawn> things;
    for (const auto& pack : world_.active) sidesOf(*pack, things);
    WinnersCamera ahead(*this), there(*this);
    there.cut(seconds, atTable);
    bool behind = dark(things, place_.position, scene_.shown->middle(), false);
    for (int k = 0, black = 0; k < kFlight; k++) {
        const float now = seconds + static_cast<float>(k) / kStepsPerSecond;
        const V3 from = ahead.place_.position;
        ahead.move(now, atTable);
        if (k) there.move(now, atTable);
        const V3 &eye = ahead.place_.position, &other = there.place_.position, &winner = there.lookAt_;
        if (physics::squared(other - eye) < 1) return false;  // it has arrived: from now on both go round alike
        if (const int side = through(things, from, eye - from)) behind = side > 0;
        black = behind && dark(things, eye, ahead.lookAt_, true) ? black + 1 : 0;
        if (black >= kBlack) return !dark(things, other, winner, through(things, winner, other - winner) > 0);  // only for a better place
    }
    return false;
}

// To where the flight would have ended
void WinnersCamera::cut(float seconds, bool atTable) {
    lookAt_ = scene_.shown->middle(), speed_ = {};
    move(seconds, atTable);  // how near the arena lets it be
    place_.position = target_, speed_ = {};
    place_.turn = physics::along(lookAt_ - place_.position);
    before_ = place_;
    jumps_++;
}

void WinnersCamera::move(float seconds, bool atTable) {
    const V3 shown = scene_.shown->middle();

    V3 way = scene_.away;
    const double round = std::max(static_cast<double>(seconds) - 0.5, 0.0) * f32(1.5707964f);
    physics::turnAbout(way, 2, atTable ? f32(0) : f32(round));
    const double step = world_.stepLength();
    const double follow = step * 5.0;
    const f32 x = (shown.x - lookAt_.x) * follow, up = shown.z - lookAt_.z, z = up * follow;
    lookAt_ = {x + lookAt_.x, (shown.y - lookAt_.y) * follow + lookAt_.y, z + lookAt_.z};

    // Nearer when the arena is in the way, for good
    constexpr float kBefore = 1.125f, kLeast = 2.5f;
    physics::Ray ray;
    const double whole = std::sqrt(way.z * way.z + way.y * way.y + way.x * way.x), one = 1.0 / whole;
    const f32 length = whole;
    ray.along = {-way.x * one, -way.y * one, -way.z * one};
    ray.from = {ray.along.x + shown.x, ray.along.y + shown.y, ray.along.z + shown.z};
    ray.length = length * distance_ - kBefore;
    ray.onlyFixed = true;
    ray.meets = {false, false, false, true};
    physics::RayHit hit;
    if (world_.space->ray(ray, hit)) {
        const f32 free = (hit.way + kBefore) / length;
        if (free < kLeast) distance_ = kLeast;
        else if (free < distance_) distance_ = free;
    }

    const f32 beside = shown.x - way.x * distance_, below = way.z * distance_;
    target_ = {beside, shown.y - way.y * distance_, shown.z - below};
    V3 left{beside - place_.position.x, shown.y - way.y * distance_ - place_.position.y, shown.z - below - place_.position.z};
    // PS2 0x213970, HD 0x383210: raise the spring target on the way from a distant player to the winner.
    if (world_.setup.rules.overdrive()) {
        const double away = std::sqrt(physics::squared(lookAt_ - place_.position));
        left.z += std::max(0.0, (away - 16) * 0.125);
    }
    const V3 pull = physics::springPull(left, speed_, 2.5, 1.375);
    const f32 rising = step * pull.z;
    speed_ = {step * pull.x + speed_.x, step * pull.y + speed_.y, rising + speed_.z};
    V3& at = place_.position;
    const f32 higher = step * speed_.z;
    at = {step * speed_.x + at.x, step * speed_.y + at.y, higher + at.z};
    place_.turn = physics::along(lookAt_ - at);
}

}  // namespace rerun::world
