#include "world/match_layout.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "data/disc.h"
#include "io/text.h"
#include "physics/number.h"
#include "world/scenery_hull.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;
using physics::Shape;
using Corner = SceneryHull::Corner;

#include "world/launch_contacts.inc"

const SceneryHull kRoad(50, 0.25);

// Grow a bank from the south rim of the installed road. The bank
// runs from the level lip down to the floor between the two arches.
struct Road {
    pita::Mesh mesh;
    std::vector<Shape> surfaces;

    explicit Road(const pita::Mesh& source, size_t partIndex = 1) {
        mesh.flags = source.flags | pita::Mesh::kNoOutline;
        auto& part = mesh.parts.emplace_back(source.parts.at(partIndex));
        part.id = 0;
        part.vertexBegin = part.triangleBegin = 0;
    }

    void triangle(V3 a, V3 b, V3 c) {
        auto normal = cross(b - a, c - a);
        if (squared(normal) < 1e-8) return;
        normalize(normal);
        auto& face = mesh.triangles.emplace_back();
        size_t i = 0;
        for (auto p : {a, b, c}) {
            face.corner[i++] = static_cast<uint16_t>(mesh.vertices.size());
            auto& v = mesh.vertices.emplace_back();
            v.position = p;
            for (int j = 0; j < 3; ++j) v.normal[j] = static_cast<int16_t>(std::round(normal[j] * 32767));
            v.uv = {static_cast<int16_t>(std::round(p.x * 36)), static_cast<int16_t>(std::round((p.y + p.z) * 36))};
        }
    }

    void sheet(V3 a, V3 b, V3 c, V3 d) {
        triangle(a, b, c);
        triangle(a, c, d);
    }

    void finish(pita::Mesh& to) {
        mesh.parts.back().vertexEnd = static_cast<uint32_t>(mesh.vertices.size());
        mesh.parts.back().triangleEnd = static_cast<uint32_t>(mesh.triangles.size());
        to = std::move(mesh);
    }
};

void bank(Road& road, const pita::Mesh& floor) {
    constexpr uint16_t vertices[] = {55, 53, 51, 49, 47, 45, 43, 41, 39, 270, 268, 266, 264, 229, 230, 217, 453};
    const auto rim = [&](size_t i) { return V3(floor.vertices.at(vertices[i]).position) + V3{0, 76, 0}; };
    // Carry the curvature of the lip partway down the slope. The
    // lower half has straight cross sections and a steeper descent.
    constexpr double bend[] = {1, 0.79, 0.48, 0.25, 0.11, 0, 0, 0, 0, 0};
    constexpr double inset[] = {0, 1.35, 2.6, 3.8, 5, 6.2, 6.5, 7, 7.25, 6.75};
    constexpr double rise[] = {0, 2.3, 3.55, 3.84, 3.4, 2.25, 2.1, 1.7, 1, 0};
    const auto row = [&](size_t i) {
        const double t = i / 9.0, z = i <= 5 ? 5.0 - i * 0.5 : (9 - i) * 0.625;
        auto outer = rim(i + 7) + V3{-inset[i], rise[i], 0};
        auto inner = rim(0) + V3{t * (60.5 - 14 * t), t * (15.5 + 6.5 * t), 0};
        inner.z = outer.z = z;
        std::array<V3, 8> points;
        for (size_t j = 0; j < points.size(); ++j) {
            const double u = j / 7.0;
            const auto back = rim(0) * (1 - u) + rim(7) * u;
            points[j] = inner * (1 - u) + outer * u + (rim(j) - back) * bend[i];
        }
        return points;
    };
    auto prev = row(0);
    for (size_t i = 1; i <= 9; ++i) {
        auto next = row(i);
        for (size_t k = 1; k < next.size(); ++k) road.sheet(prev[k - 1], prev[k], next[k], next[k - 1]);
        auto lower = [](V3 v) { return V3{v.x, v.y, 0}; };
        auto a = prev.front(), d = next.front();
        road.sheet(a, d, lower(d), lower(a));
        auto b = prev.back(), c = next.back(), p = b, q = c;
        p.z = q.z = 5;
        road.sheet(b, p, q, c);
        road.sheet(rim(i + 6), rim(i + 7), q, p);
        prev = next;
    }
}

void plug(Road& road) {
    constexpr int sides = 27;
    const auto at = [](int i) {
        // The north spoke of mxSP3Plug is 1/6 degree clockwise from +y.
        const double angle = (0.25 - 1.0 / 2160 + (i % sides) / double(sides)) * 2 * std::numbers::pi;
        const auto direction = physics::sineCosine(angle);
        return V3{direction.cosine, direction.sine, 0};
    };
    for (int i = 0; i < sides; ++i) {
        auto a = at(i) * 5.55, b = at(i + 1) * 5.55;
        road.triangle({}, a, b);
        road.sheet(b, a, a - V3{0, 0, 6.125}, b - V3{0, 0, 6.125});
    }
}

// Six circular stands under the alien tubes. Both files have the
// same three bevels on the model. The later hull keeps two rings.
void tubeStand(Pack& pack, bool later) {
    auto shape = pack.body->body->shapes.at(0);
    shape.points.clear();
    shape.radius = later ? 1 : 0.125;
    for (int i = 0; i < 16; ++i) {
        const double angle = std::numbers::pi * i / 8;
        const auto direction = physics::sineCosine(angle);
        auto ring = [&](double radius, double z) {
            shape.points.emplace_back(direction.cosine * radius / 32, direction.sine * radius / 32, z / 32);
        };
        if (later) {
            ring(81, -33);
            if (i % 2 == 0) ring(65, 4);
        } else {
            ring(82, -2);
            ring(68, 31);
            ring(65, 36);
        }
    }
    pack.world.space->reshape(*pack.root().body, {shape});
}

}  // namespace

void launchSolids(World& world, bool xbox) {
    const bool later = world.setup.rules.overdrive();
    constexpr SceneryTurn turns[] = {
        {-2126, -1160, 225, 1, 0, 0x17400000u},
        {-1510, 780, 1385, 7, 0, 0},
        {2634, 1515, 224, 0, 0, 0x67200000u},
        {1864, -1062, 0, 0, 0x7b600000u, 0x7b400000u},
    };
    for (auto& p : world.level->packs) {
        const auto n = lowerText(p->shared->name());
        if (n == "cfsp3kalientubebase" && xbox == later) tubeStand(*p, later);
        if (n == "cfsp1teleporter" || n == "dwsp3speedrampbase1" || n == "jhsp3speedrampbase2" ||
            n == "cfsp3speedramptop" || n == "jhsp3speedramptop1") matchTurns(*p, turns, later);
        if (n == "dwsp3bulb") {
            // The two outer pairs are one grid unit apart in x in
            // HD and two apart on Xbox. Keep the same sorting ties.
            auto pose = p->body->place;
            if (std::abs(pose.position.y + 80.25) < 0.04 && std::abs(std::abs(pose.position.x) - 92.75) < 0.1) {
                pose.position.x = (pose.position.x < 0 ? (later ? -2967 : -2966) : (later ? 2968 : 2969)) / 32.0;
                p->setPlace(pose, false);
            }
        }
        if (world.setup.mode != pita::GameMode::Flags || xbox) continue;
        if (n == "cfsp3winnerscircle" && !later) p->setPlace({{0, -91, 5}, {}}, false);
        if (n != "cfgenericwinnercircleanim0") continue;
        auto pose = p->body->place;
        pose.turn = {0.5, -0.5, -0.5, -0.5};
        if (!later) {
            pose.position = {0, -91, 4.75};
            auto& root = *p->root().body;
            std::vector<physics::Shape> shapes;
            for (auto index : root.body->shapes) {
                auto shape = p->body->body->shapes.at(index);
                if (shape.kind == physics::ShapeKind::Point && shape.radius == 7) {
                    shape.type = 0;
                    shape.flags = 128;
                    shape.radius = 4;
                    shape.points.front() = rotateBack(pose.turn, {0, 0, 0.3125});
                }
                shapes.push_back(shape);
            }
            world.space->reshape(root, std::move(shapes));
        }
        p->setPlace(pose, false);
    }
}

void launchRoad(World& world, const pita::Level& file) {
    const auto* base = world.data().pack("cfSP3Terrain");
    if (!base || !base->mesh) throw FormatError("missing launch pad");
    const auto* platform = world.data().pack("cfSP3Platform");
    if (!platform || !platform->mesh) throw FormatError("missing launch platform");
    const auto bytes = world.data().file("rtd/" + base->name + ".drp");
    if (!bytes) throw FormatError("missing launch road");
    for (bool cap : {false, true}) {
        auto data = std::make_shared<pita::Pack>(pita::readPack(*bytes, base->layout));
        data->name = cap ? "mxSP3Plug" : "mxSP3RaceRampF";
        auto item = extraInstance(world, file, *base);
        Road road(*base->mesh);
        const auto origin = cap ? V3{-1, 17, 508} * 0.03125 : V3{0, -76, 0};
        if (cap) {
            plug(road);
            kRoad.append(road.surfaces, *platform->mesh, kCap, kCapPieces, origin);
        } else {
            bank(road, *base->mesh);
            kRoad.append(road.surfaces, *base->mesh, kBank, kBankPieces, origin);
        }
        for (auto& o : data->objects) if (o.mesh) {
            if (o.mesh.get() != data->mesh) throw FormatError("unexpected launch road detail");
            road.finish(*o.mesh);
        }
        world.reshape(*item, data);
        item->setPlace({origin, {}}, false);
        world.space->reshape(*item->root().body, std::move(road.surfaces));
        world.level->packs.push_back(item);
    }
}

// On the Xbox disc the road ends before the small bank at the
// castle. Build it against the nearest lip of the local road.
// The six rounded contacts are offsets in grid steps from that lip.
void castleRamp(World& world, const pita::Level& file) {
    const auto* terrain = world.data().pack("cfTR3Terrain");
    if (!terrain || !terrain->mesh) throw FormatError("missing castle terrain");
    const auto* base = world.data().pack("cfTR3Castle");
    if (!base || !base->mesh) throw FormatError("missing castle");
    const auto bytes = world.data().file("rtd/" + base->name + ".drp");
    if (!bytes) throw FormatError("missing castle road");
    auto data = std::make_shared<pita::Pack>(pita::readPack(*bytes, base->layout));
    data->name = "mxTR3RampExt";
    auto item = extraInstance(world, file, *base);
    // Use the timber on the adjoining ramp for the top and the same rock for its sides.
    Road road(*base->mesh, 4);
    const auto& lip = terrain->mesh->vertices.at(1277).position;
    const auto& rim = terrain->mesh->vertices.at(1725).position;
    const auto at = [](int x, int y, int z) { return V3{double(x), double(y), double(z)} * 0.03125; };
    const V3 from{lip[0], lip[1], lip[2]}, to{rim[0], rim[1], rim[2]};
    const V3 side = to - from;
    const auto piece = [&](std::initializer_list<V3> points) {
        auto& shape = road.surfaces.emplace_back(kRoad.make());
        shape.points.assign(points);
    };
    piece({at(285, 269, 55), at(96, 189, -11), at(79, 314, 84), at(152, 331, 81), at(136, 390, -3),
           at(280, 261, -6), at(274, 225, -10)});
    piece({at(240, 307, 29), at(153, 326, 79), at(269, 332, 2), at(288, 259, 2)});
    piece({at(292, 258, 0), at(157, 325, 94), at(242, 267, 30), at(281, 218, 0)});
    piece({at(282, 255, 59), at(149, 319, 87), at(239, 278, 47), at(284, 252, -6)});
    piece({side + at(133, -354, 144), at(71, 317, 92), at(117, 347, 60), at(152, 333, 92)});
    piece({at(186, 355, 28), side + at(137, -354, 143), at(156, 332, 91), at(271, 339, -3)});

    const V3 a = at(94, 185, -6), b = at(278, 217, -6), c = at(300, 259, -10);
    const V3 d = at(273, 342, -10), e = at(132, 400, -10);
    const V3 top = at(154, 326, 100), left = at(66, 317, 98), right = at(290, 261, 65);
    road.sheet(a, b, right, left);
    road.triangle(left, right, top);
    for (auto& v : road.mesh.vertices) {
        v.uv = {static_cast<int16_t>(std::round(v.position[0] * 144)),
                static_cast<int16_t>(std::round((v.position[1] + v.position[2]) * 96))};
    }
    auto& topPart = road.mesh.parts.front();
    topPart.vertexEnd = static_cast<uint32_t>(road.mesh.vertices.size());
    topPart.triangleEnd = static_cast<uint32_t>(road.mesh.triangles.size());
    auto rock = base->mesh->parts.at(6);
    rock.id = 1;
    rock.vertexBegin = topPart.vertexEnd;
    rock.triangleBegin = topPart.triangleEnd;
    road.mesh.parts.push_back(rock);
    road.triangle(b, c, right);
    road.sheet(c, d, top, right);
    road.triangle(d, e, top);
    road.triangle(e, left, top);
    road.triangle(e, a, left);
    for (auto& o : data->objects) if (o.mesh) {
        if (o.mesh.get() != data->mesh) throw FormatError("unexpected castle terrain detail");
        road.finish(*o.mesh);
    }
    world.reshape(*item, data);
    item->setPlace({from, {}}, false);
    world.space->reshape(*item->root().body, std::move(road.surfaces));
    world.level->packs.push_back(item);
}

}  // namespace rerun::world
