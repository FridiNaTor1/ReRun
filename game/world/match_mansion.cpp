#include "world/match_layout.h"

#include <algorithm>
#include <cmath>

#include "data/disc.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/scenery_hull.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::Shape;
using physics::V3;

void trunk(Pack& pack, bool later, bool tall) {
    auto shape = pack.body->body->shapes.at(0);
    shape.radius = tall ? (later ? 2.75 : 3.5) : (later ? 3 : 4);
    shape.priority = later ? 200 : 50;
    shape.material = later ? 27 : 26;
    if (!tall) shape.points[1] = later ? V3{0, 0, 6} : V3{8, 0, 0};
    pack.world.space->reshape(*pack.root().body, {shape});
}

void rocks(World& world, const pita::Level& file, bool later) {
    constexpr GridPose bank[] = {
        {6731, 70, 1514, 0x5d6003fbu}, {6699, 342, 1491, 0xc0a00000u},
        {6767, 603, 1456, 0x917f13f8u}, {6874, -584, 1516, 0xda4027feu},
    };
    auto& roots = world.level->packs;
    if (!later) {
        std::erase_if(roots, [](const Ref<Pack>& p) {
            const auto name = lowerText(p->shared->name());
            const auto x = p->body->place.position.x;
            return (name == "cftrfrockpilealarge" || name == "cftrfrockpileblarge") && x > 209 && x < 215;
        });
        return;
    }
    for (size_t i = 0; i < std::size(bank); ++i) {
        const auto* model = world.data().pack(i == 1 ? "cfTRFRockPileBLarge" : "cfTRFRockPileALarge");
        if (!model) throw FormatError("missing mansion rocks");
        auto rock = extraInstance(world, file, *model);
        auto [x, y, z, turn] = bank[i];
        rock->setPlace({V3{double(x), double(y), double(z)} * 0.03125, physics::Q4(pita::arenaTurn(turn, later))}, false);
        roots.push_back(rock);
    }
}

// Both editions draw the same arches, fountain and rock faces, but
// group the corners into different solids. A corner is a local mesh
// vertex rounded to the contact grid plus a signed offset in 32nds.
using Corner = SceneryHull::Corner;

#include "world/mansion_contacts.inc"

struct Partition {
    std::span<const Corner> corners;
    std::span<const uint8_t> hulls;  // radius in eighths, count, then indices
};

struct Change {
    std::string_view xbox, hd;
    Partition original, later;
};

constexpr Change kChanges[] = {
    {"cftr1fgargoylearcha", "cftr1fgargoylearcha", {kBaseXbox, kBaseXboxHulls}, {kBaseLater, kBaseLaterHulls}},
    {"cftr1fgargoylearchaa", "cftr1fgargoylearchaa", {kArchAXbox, kArchAXboxHulls}, {kArchALater, kArchALaterHulls}},
    {"cftr1fgargoylearchbb", "cftr1fgargoylearchbb", {kArchBXbox, kArchBXboxHulls}, {kArchBLater, kArchBLaterHulls}},
    {"dwtr1mountaind0", "dwtr1mountaind0", {kCliffDXbox, kCliffDXboxHulls}, {kCliffDLater, kCliffDLaterHulls}},
    {"dwtr1mountaine0", "jhtr1mountaine3", {kCliffEXbox, kCliffEXboxHulls}, {kCliffELater, kCliffELaterHulls}},
    {"cftr1kfountain", "cftr1kfountain", {kFountainXbox, kFountainXboxHulls}, {kFountainLater, kFountainLaterHulls}},
    {"cftr1kgatehouse", "dwtr1kgatehouse", {kGatehouseXbox, kGatehouseXboxHulls}, {kGatehouseLater, kGatehouseLaterHulls}},
};

// The den trigger belongs to a separate actor on Xbox and the cliff
// on the later discs. Keep its handlers and move the four vertical
// edges by the measured world-space differences, in 32nds.
Shape den(Pack& pack, Shape sensor, bool later) {
    constexpr V3 shift[] = {{11, -31, -30}, {8, -14, -30}, {12, -12, -30}, {16, -29, -30}};
    constexpr size_t edge[] = {0, 1, 2, 3, 3, 0, 1, 2};
    if (sensor.type != 4 || sensor.points.size() != std::size(edge)) throw FormatError("unexpected den trigger");
    for (size_t i = 0; i < sensor.points.size(); ++i)
        sensor.points[i] += rotateBack(pack.body->place.turn, shift[edge[i]] * (later ? 0.03125 : -0.03125));
    return sensor;
}

// The later gatehouse has a separate rectangular barrier behind it.
// Xbox has no such actor. Attach the barrier to the fixed gatehouse.
Shape barrier(Pack& pack, Shape hull) {
    const physics::Pose place{{-3690.0 / 32, -3536.0 / 32, 1084.0 / 32}, physics::Q4(pita::arenaTurn(0xf2a00000u, true))};
    hull.radius = 0.25;
    hull.points.clear();
    for (int z : {-60, 60})
        for (int y : {-40, 40})
            for (int x : {-25, 25})
                hull.points.push_back(pointBack(pack.body->place, point(place, {double(x), double(y), double(z)})));
    return hull;
}

void contacts(Pack& pack, const Change& change, bool later) {
    const auto& source = pack.body->body->shapes;
    const auto* mesh = pack.shared->data.mesh;
    if (source.empty() || !mesh) return;
    const auto& set = later ? change.later : change.original;
    std::vector<V3> points;
    for (const auto& c : set.corners) {
        const auto& v = mesh->vertices.at(c.vertex).position;
        points.emplace_back((std::round(v[0] * 32.0) + c.x) / 32, (std::round(v[1] * 32.0) + c.y) / 32,
                            (std::round(v[2] * 32.0) + c.z) / 32);
    }
    std::vector<Shape> shapes;
    if (later && change.xbox == "cftr1kfountain") {
        auto& line = shapes.emplace_back(source.back());
        line.kind = physics::ShapeKind::Line;
        line.material = 26;
        line.radius = 2;
        line.points = {{0, 0, 2}, {0, 0, 4}};
    }
    const auto base = std::ranges::find_if(source, [](const Shape& s) { return s.kind == physics::ShapeKind::Hull && s.type == 0; });
    if (base == source.end()) return;
    for (auto row = set.hulls; !row.empty();) {
        auto& hull = shapes.emplace_back(*base);
        hull.radius = row[0] / 8.0;
        hull.points.clear();
        for (auto index : row.subspan(2, row[1])) hull.points.push_back(points.at(index));
        row = row.subspan(2 + row[1]);
    }
    if (!later && change.hd == "jhtr1mountaine3") shapes.push_back(den(pack, source.back(), false));
    if (later && change.xbox == "cftr1kgatehouse") shapes.push_back(barrier(pack, *base));
    pack.world.space->reshape(*pack.root().body, std::move(shapes));
}

void position(Pack& pack, const GridPose& pose) {
    const auto [x, y, z, turn] = pose;
    pack.setPlace({V3{double(x), double(y), double(z)} * 0.03125, physics::Q4(pita::arenaTurn(turn, pack.world.setup.rules.overdrive()))}, false);
}

const SceneryHull kMountain(50);
#include "world/mansion_mountains.inc"

// A mountain that only the original has, from the same or a similar one here under its own name, so that contacts know the same actor
void mountain(World& world, const pita::Level& file, std::string_view like, const char* name, const GridPose& at,
              std::span<const int16_t> moves = {}, std::span<const Corner> corners = {}, std::span<const uint8_t> hulls = {}) {
    const auto* model = world.data().pack(like);
    const auto bytes = model ? world.data().file("rtd/" + model->name + ".drp") : std::nullopt;
    if (!bytes) throw FormatError("missing mansion mountain");
    auto shape = std::make_shared<pita::Pack>(pita::readPack(*bytes, model->layout));
    shape->name = name;
    pita::Mesh* mesh = nullptr;
    for (auto& object : shape->objects) {
        if (!object.mesh || moves.empty()) continue;
        mesh = &*object.mesh;
        if (mesh->vertices.size() * 3 != moves.size()) throw FormatError("unexpected mansion mountain");
        const auto old = mesh->vertices;
        const auto move = [&](Vec3& p, size_t i) {
            for (size_t k = 0; k < 3; ++k) p[k] = std::round(old[i].position[k] * 32) / 32 + moves[3 * i + k] / 32.0f;
        };
        for (size_t i = 0; i < old.size(); ++i) move(mesh->vertices[i].position, i);
        for (auto& outline : mesh->outlines)
            for (auto& p : outline.positions) {
                const auto it = std::ranges::find_if(old, [&](const auto& v) { return v.position == p; });
                if (it != old.end()) move(p, static_cast<size_t>(it - old.begin()));
            }
    }
    auto copy = extraInstance(world, file, *model);
    world.reshape(*copy, shape);
    if (mesh) {
        std::vector<physics::Shape> shapes;
        kMountain.append(shapes, *mesh, corners, hulls);
        world.space->reshape(*copy->root().body, std::move(shapes));
    }
    position(*copy, at);
    world.level->packs.push_back(copy);
}

}  // namespace

void mansionScenery(World& world, const pita::Level& file, bool xbox) {
    const bool later = world.setup.rules.overdrive();
    if (xbox != later) return;
    rocks(world, file, later);
    if (!later) {
        // The original has three more mountains. J is O at a second place, the later discs retain O with all 20 hulls. I has the
        // faces of O and K those of M, with the corners elsewhere, and 9 and 10 hulls of their own.
        mountain(world, file, "cfTR1Mountaino", "cfTR1Mountainj", {2396, 12526, -1111, 0});
        mountain(world, file, "cfTR1Mountaino", "cfTR1Mountaini", {4668, 7276, -1111, 0}, kIMoves, kICorners, kIHulls);
        mountain(world, file, "cfTR1Mountainm", "cfTR1Mountaink", {1450, 8528, -1111, 0}, kKMoves, kKCorners, kKHulls);
    }
    auto& roots = world.level->packs;
    if (world.setup.mode == pita::GameMode::Flags) {
        if (later) {
            std::erase_if(roots, [](const auto& p) { return sameText(p->shared->name(), "jhTR1TeeteringHayCart0"); });
        } else {
            auto* cart = world.data().pack("jhTR1TeeteringHayCart0");
            if (!cart) throw FormatError("missing cart");
            roots.push_back(extraInstance(world, file, *cart));
        }
    }
    std::erase_if(roots, [later](const auto& p) {
        auto n = lowerText(p->shared->name());
        if (later) return n == "cftr1mountaini" || n == "cftr1mountainj" || n == "cftr1mountaink";
        return n == "rhtr1collisionblockhack";
    });
    for (auto& p : roots) {
        const auto n = lowerText(p->shared->name());
        if (n == "jhtr1critterden")
            world.space->reshape(*p->root().body, {den(*p, p->body->body->shapes.at(0), true)});
        if (n == "cftr3treestraightc1" || n == "cftr3treestraighta1") trunk(*p, later, n == "cftr3treestraighta1");
        if (n == "jhtr1teeteringhaycart0")
            position(*p, later ? GridPose{3157, 594, 736, 0xf97ff814u} : GridPose{3158, 594, 737, 0xf95ff814u});
        if (n == "cftr1kgatehouse" || n == "dwtr1kgatehouse")
            position(*p, later ? GridPose{-3127, -2389, -48, 0x50800000u} : GridPose{-3126, -2388, -47, 0x50800000u});
        if (n == "dwtr1mountaind0")
            position(*p, later ? GridPose{-1210, 2208, -1115, 0} : GridPose{-1209, 2209, -1115, 0});
        if (n == "dwtr1mountaine0" || n == "jhtr1mountaine3")
            position(*p, later ? GridPose{-4055, 2214, -1038, 0} : GridPose{-4054, 2214, -1038, 0});
        for (const auto& change : kChanges)
            if (n == (later ? change.xbox : change.hd)) contacts(*p, change, later);
    }
}

}  // namespace rerun::world
