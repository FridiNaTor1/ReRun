#include "world/match_layout.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include "data/disc.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Part {
    uint16_t vertex;
    physics::Pose pose;
};

struct Corner {
    uint16_t vertex;
    int8_t x, y, z;
};

#include "world/junkyard_changes.inc"

// Each tyre and each block is a separate solid. Join triangles at
// texture seams too, but ignore the degenerate joins between strips.
void arrange(pita::Mesh& mesh, std::span<const Part> parts) {
    std::vector<size_t> component(mesh.vertices.size());
    std::iota(component.begin(), component.end(), 0);
    const auto root = [&](size_t i) {
        while (component.at(i) != i) i = component[i];
        return i;
    };
    std::map<Vec3, size_t> positions;
    for (size_t i = 0; i < component.size(); ++i)
        component[i] = positions.emplace(mesh.vertices[i].position, i).first->second;
    for (const auto& t : mesh.triangles) {
        const auto [a, b, c] = t.corner;
        if (a == b || a == c || b == c) continue;
        component[root(b)] = root(a);
        component[root(c)] = root(a);
    }
    std::vector<const physics::Pose*> poses(component.size());
    for (const auto& p : parts) poses[root(p.vertex)] = &p.pose;
    const auto pose = [&](size_t i) { return poses[root(i)]; };

    // Keep indices intact for the contact corners. The expanded
    // outline also has vertices just outside the visible triangles.
    for (auto& outline : mesh.outlines) {
        std::vector<bool> keep;
        for (auto& v : outline.positions) {
            const auto it = positions.find(v);
            const auto closest = [&] {
                return std::ranges::min_element(mesh.vertices, {}, [&](const auto& vertex) {
                    return physics::squared(physics::V3(vertex.position) - physics::V3(v));
                }) - mesh.vertices.begin();
            };
            const auto* at = pose(it != positions.end() ? it->second : static_cast<size_t>(closest()));
            keep.push_back(at != nullptr);
            v = at ? Vec3(physics::point(*at, v)) : Vec3{};
        }
        std::vector<uint16_t> remap(outline.faces.size() + 1);
        std::vector<pita::OutlineEdge> faces;
        for (size_t i = 0; i < outline.faces.size(); ++i) {
            const auto& face = outline.faces[i];
            if (!keep.at(face.index[0])) continue;
            faces.push_back(face);
            remap[i + 1] = static_cast<uint16_t>(faces.size());
        }
        outline.faces = std::move(faces);
        std::erase_if(outline.edges, [&](const auto& edge) { return !keep.at(edge.index[0]); });
        for (auto& e : outline.edges)
            for (size_t j = 2; j < 4; ++j) e.index[j] = remap.at(e.index[j]);
    }
    for (size_t i = 0; i < component.size(); ++i) {
        auto& v = mesh.vertices[i];
        if (const auto* at = pose(i)) {
            v.position = physics::point(*at, v.position);
            const auto n = physics::rotate(at->turn, {double(v.normal[0]), double(v.normal[1]), double(v.normal[2])});
            for (int axis = 0; axis < 3; ++axis)
                v.normal[axis] = static_cast<int16_t>(std::clamp(std::lround(n[axis].value()), -32767L, 32767L));
        } else v.position = {};
    }
    mesh.strip.clear();
    std::vector<pita::Triangle> triangles;
    for (auto& part : mesh.parts) {
        const auto begin = part.triangleBegin;
        part.triangleBegin = static_cast<uint32_t>(triangles.size());
        for (size_t i = begin; i < part.triangleEnd; ++i) {
            const auto& t = mesh.triangles.at(i);
            const auto [a, b, c] = t.corner;
            if (a != b && b != c && a != c && pose(a)) triangles.push_back(t);
        }
        part.triangleEnd = static_cast<uint32_t>(triangles.size());
    }
    mesh.triangles = std::move(triangles);
}

void contacts(Pack& pack, std::span<const Corner> corners, bool later) {
    const auto& vertices = pack.shared->data.mesh->vertices;
    auto shape = pack.body->body->shapes.at(0);
    shape.radius = later ? 0.5 : 0.125;
    shape.material = later ? 27 : 11;
    shape.points.clear();
    for (const auto c : corners) {
        const auto& p = vertices.at(c.vertex).position;
        const auto grid = [](float v, int delta) { return (std::round(v * 32.0) + delta) / 32; };
        shape.points.emplace_back(grid(p[0], c.x), grid(p[1], c.y), grid(p[2], c.z));
    }
    pack.world.space->reshape(*pack.root().body, {shape});
}

void place(Pack& pack, int x, int y, int z, uint32_t turn) {
    pack.setPlace({{x / 32.0, y / 32.0, z / 32.0}, physics::Q4(pita::arenaTurn(turn, pack.world.setup.rules.overdrive()))}, false);
}

// On the later discs the two distinct tyre piles and the four
// scrap blocks are gone. Their parts are all in piles C and A.
void originalPile(World& world, const pita::Level& file, std::string_view source, const char* name,
                  std::span<const Part> parts, std::span<const Corner> corners, int x, int y, int z, uint32_t turn) {
    const auto it = std::ranges::find_if(file.instances, [&](const auto& item) { return sameText(item.pack->name, source); });
    if (it == file.instances.end()) throw FormatError("missing junkyard pile");
    const auto bytes = world.data().file("rtd/" + it->pack->name + ".drp");
    if (!bytes) throw FormatError("missing junkyard model");
    auto data = std::make_shared<pita::Pack>(pita::readPack(*bytes, it->pack->layout));
    data->name = name;
    for (auto& object : data->objects)
        if (object.mesh) arrange(*object.mesh, parts);
    auto p = extraInstance(world, file, *it->pack);
    world.reshape(*p, data);
    contacts(*p, corners, false);
    place(*p, x, y, z, turn);
    world.level->packs.push_back(p);
}

}  // namespace

void junkyardScenery(World& world, const pita::Level& file) {
    const bool later = world.setup.rules.overdrive();
    const bool race = world.setup.mode == pita::GameMode::Race;
    auto& roots = world.level->packs;
    // Race clears the north road and moves the tower and shack
    // westward. The other two events share the same pile layout.
    const auto pile = [](std::string_view name) { return name.starts_with("cfds4tireclump") || name.starts_with("cfds4cubeclump"); };
    std::erase_if(roots, [&](const Ref<Pack>& p) { return pile(lowerText(p->shared->name())); });
    for (const auto& p : roots) {
        const auto name = lowerText(p->shared->name());
        // The visible ground has the same triangles, but its contact
        // partition was rebuilt. Use the later partition when installed.
        if (name == "cfds4terrain" && later && world.data().laterArena()) {
            const auto* ground = world.data().laterArena()->pack("dwDS4Terrain");
            if (!ground) throw FormatError("missing later junkyard ground");
            auto body = physics::packData(*ground, world.space->adjustBody);
            if (body.frames.size() != 1 || body.frames.front().shapes.size() != body.shapes.size())
                throw FormatError("unexpected junkyard ground frames");
            world.space->reshape(*p->root().body, std::move(body.shapes));
        }
        if (name == "cfdsfriga") {
            if (later) place(*p, 3664, 2361, 261, 0x5a800000u);
            else place(*p, 3942, 2394, 280, 0x5a800000u);
        }
        if (name == "cfdsfrigb") {
            if (later) place(*p, 3520, 2612, 272, 0x7e000000u);
            else place(*p, 3521, 2613, 272, 0x7e200000u);
        }
        if (name == "cfds4kdjunkshack" && race) {
            if (later) place(*p, 3778, 1540, 262, 0x81800000u);
            else place(*p, 3930, 1551, 262, 0x80000000u);
        }
        if (name == "cfds2fwatertower" || name == "cfds2fwatertowerbarrel") {
            const bool barrel = name.ends_with("barrel");
            if (later) place(*p, race ? 3857 : 3993, race ? 1097 : 1107, barrel ? 660 : 428, 0);
            else place(*p, 3994, 1107, barrel ? 661 : 428, 0);
        }
    }
    const auto add = [&](std::string_view name, int x, int y, int z, uint32_t turn) {
        const auto it = std::ranges::find_if(file.instances, [&](const auto& item) { return sameText(item.pack->name, name); });
        if (it == file.instances.end()) throw FormatError("missing junkyard pile");
        auto p = extraInstance(world, file, *it->pack);
        place(*p, x, y, z, turn);
        if (name == "cfDS4TireClumpA") contacts(*p, later ? std::span(kTyresALap) : std::span(kTyresAOriginal), later);
        if (name == "cfDS4TireClumpB") contacts(*p, later ? std::span(kTyresBLap) : std::span(kTyresBOriginal), later);
        if (name == "cfDS4CubeClumpA") {
            if (later) contacts(*p, kCubesALap, true);
            else contacts(*p, kCubesAOriginal, false);
        }
        roots.push_back(p);
    };
    if (!race || !later) {
        add("cfDS4TireClumpA", 3296, 2656, 261, 0);
        if (later) add("cfDS4TireClumpC", 3772, 2522, 262, 0xa9000000u);
        else add("cfDS4TireClumpC", 3869, 2484, 263, 0xa8e00000u);
        add("cfDS4CubeClumpA", 2879, later ? 1638 : 1639, 262, 0);
    }
    add("cfDS4TireClumpB", 2352, later ? 2252 : 2253, 349, later ? 0xf303000au : 0xf2e3000au);
    add("cfDS4TireClumpB", 2944, 2944, 304, later ? 0x1ba02c1au : 0x1ba0301au);
    add("cfDS4CubeClumpA", later ? 2528 : 2529, 2354, later ? 313 : 314, 0);
    if (later) {
        add("cfDS4TireClumpA", 3792, 595, 263, 0);
        add("cfDS4TireClumpA", race ? 3807 : 3958, race ? 1293 : 1312, 263, 0x80200008u);
        add("cfDS4CubeClumpA", 2398, 1748, 360, 0x80405000u);
    } else {
        originalPile(world, file, "cfDS4TireClumpC", "cfDS4TireClumpD", kTyresD, kTyresDHull, 3792, 595, 263, 0);
        originalPile(world, file, "cfDS4TireClumpC", "cfDS4TireClumpE", kTyresE, kTyresEHull, 3958, 1312, 263, 0x80000009u);
        originalPile(world, file, "cfDS4CubeClumpA", "cfDS4CubeClumpB", kCubesB, kCubesBHull, 2463, 1716, 393, 0x80205400u);
    }
}

}  // namespace rerun::world
