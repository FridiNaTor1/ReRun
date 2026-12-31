#include "world/match_layout.h"

#include <algorithm>
#include <cmath>

#include "data/disc.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Inset {
    uint16_t vertex;
    int8_t x, y, z;
};

enum class Model { CaveA, CaveB, CaveC, MossA, MossB, MossC, Ramp, BushA, BushB, RockF, RockG, Pillar };

struct Addition {
    Model model;
    int16_t x, y, z;
    uint32_t turn;
    bool race;
};

#include "world/temple_changes.inc"

// Each row names the instance to copy on the local disc and the
// resulting object on the other course. No attached packs or scripts.
struct Piece {
    const char *source, *name;
    float scale = 1;
    Vec3 offset{};
};

constexpr Piece kPieces[] = {
    {"cfJG3Chokerockd", "cfJG3CaveRockA", 0.364076f, {-0.004034f, 0.017213f, -1.087138f}},
    {"dwJGFrockF", "cfJG3CaveRockB", 0.6f},
    {"cfJG3Chokerockc", "cfJG3CaveRockC", 0.375f, {0.251523f, -0.054276f, 0.568686f}},
    {"dwJG3FMossRockA", "cfJG3FMossRockA"},
    {"dwJG3FMossRockB", "cfJG3FMossRockB"},
    {"dwJG3FMossRockC", "cfJG3FMossRockC"},
    {"cfJG3KRamp", "cfJG3KRamp"},
    {"dwJGFbushA0", "cfJGFbushA"},
    {"dwJGFbushB0", "cfJGFbushB"},
    {"dwJGFrockF", "cfJGFrockF"},
    {"dwJGFrockG", "cfJGFrockG"},
    {"cfJG3pillars", "rhJG3pillar", 1, {-13.245525f, -37.08395f, -11.535655f}},
};

// Each column is separate in the mesh. Keep the triangles and
// outlines of just the column that stands on its own in the race.
// Leave vertex indices intact for the contact offsets.
void column(pita::Mesh& mesh) {
    const auto keep = [](const Vec3& p) { return std::abs(p[0]) < 10 && std::abs(p[1]) < 10; };
    std::vector<pita::Triangle> triangles;
    for (auto& part : mesh.parts) {
        const auto begin = part.triangleBegin;
        part.triangleBegin = static_cast<uint32_t>(triangles.size());
        for (size_t i = begin; i < part.triangleEnd; ++i) {
            const auto& t = mesh.triangles.at(i);
            if (keep(mesh.vertices.at(t.corner[0]).position)) triangles.push_back(t);
        }
        part.triangleEnd = static_cast<uint32_t>(triangles.size());
    }
    mesh.triangles = std::move(triangles);
    for (auto& outline : mesh.outlines) {
        // Face numbers start at one. Zero denotes the open side.
        std::vector<uint16_t> moved(outline.faces.size() + 1);
        std::vector<pita::OutlineEdge> faces;
        for (size_t i = 0; i < outline.faces.size(); ++i) {
            const auto& face = outline.faces[i];
            if (!keep(outline.positions.at(face.index[0]))) continue;
            faces.push_back(face);
            moved[i + 1] = static_cast<uint16_t>(faces.size());
        }
        outline.faces = std::move(faces);
        std::erase_if(outline.edges, [&](const auto& edge) { return !keep(outline.positions.at(edge.index[0])); });
        for (auto& edge : outline.edges)
            for (size_t i = 2; i < 4; ++i) edge.index[i] = moved.at(edge.index[i]);
        for (auto& p : outline.positions)
            if (!keep(p)) p = {};
    }
    for (auto& v : mesh.vertices)
        if (!keep(v.position)) v.position = {};
}

std::shared_ptr<pita::Pack> transformed(World& world, const pita::Pack& source, Model model) {
    const auto& piece = kPieces[static_cast<size_t>(model)];
    const auto bytes = world.data().file("rtd/" + source.name + ".drp");
    if (!bytes) throw FormatError("missing JG3 scenery");
    auto data = std::make_shared<pita::Pack>(pita::readPack(*bytes, source.layout));
    data->name = piece.name;
    for (auto& object : data->objects) {
        if (!object.mesh) continue;
        const auto move = [&](Vec3& p) {
            for (size_t i = 0; i < 3; ++i) p[i] = p[i] * piece.scale + piece.offset[i];
        };
        for (auto& v : object.mesh->vertices) move(v.position);
        for (auto& outline : object.mesh->outlines)
            for (auto& p : outline.positions) move(p);
        if (model == Model::Pillar) column(*object.mesh);
    }
    return data;
}

void contacts(Pack& pack, std::span<const Inset> offsets, std::initializer_list<size_t> counts, double radius, double secondRadius = 0) {
    const auto& mesh = *pack.shared->data.mesh;
    const auto& first = pack.body->body->shapes.at(0);
    std::vector<physics::Shape> shapes;
    for (const auto count : counts) {
        auto& s = shapes.emplace_back(first);
        s.radius = radius;
        s.points.clear();
        for (const auto& c : offsets.first(count)) {
            const auto& v = mesh.vertices.at(c.vertex).position;
            const auto grid = [](float x, int delta) { return (std::round(x * 32.0) + delta) / 32.0; };
            s.points.push_back({grid(v[0], c.x), grid(v[1], c.y), grid(v[2], c.z)});
        }
        offsets = offsets.subspan(count);
    }
    if (secondRadius) shapes.at(1).radius = secondRadius;
    pack.world.space->reshape(*pack.root().body, std::move(shapes));
}

void additions(World& world, const pita::Level& file, bool later, bool race) {
    auto& roots = world.level->packs;
    std::array<std::shared_ptr<pita::Pack>, std::size(kPieces)> models;
    const auto add = [&](const Addition& change) {
        const size_t i = static_cast<size_t>(change.model);
        const auto& piece = kPieces[i];
        const auto it = std::ranges::find_if(file.instances, [&](const pita::Instance& item) { return sameText(item.pack->name, piece.source); });
        if (it == file.instances.end()) throw FormatError("missing JG3 model");
        auto pack = extraInstance(world, file, *it->pack);
        if (change.model <= Model::CaveC || change.model == Model::Pillar) {
            if (!models[i]) models[i] = transformed(world, *it->pack, change.model);
            world.reshape(*pack, models[i]);
            if (pack->body->body->startsAsleep) pack->body->rest = physics::Rest::Asleep;
            switch (change.model) {
                case Model::CaveA: contacts(*pack, kCaveA, {14}, 0.125); break;
                case Model::CaveB: contacts(*pack, kCaveB, {10}, 0.125); break;
                case Model::CaveC: contacts(*pack, kCaveC, {14}, 0.125); break;
                case Model::Pillar: contacts(*pack, kPillar, {20, 18}, 0.25, 0.5); break;
                default: break;
            }
        }
        const physics::V3 at{change.x / 32.0, change.y / 32.0, change.z / 32.0};
        pack->setPlace({at, physics::Q4(pita::arenaTurn(change.turn, later))}, false);
        roots.push_back(pack);
    };
    if (later) {
        for (const auto& change : kOriginal) {
            if (change.race && !race) continue;
            const auto& piece = kPieces[static_cast<size_t>(change.model)];
            const physics::V3 at{change.x / 32.0, change.y / 32.0, change.z / 32.0};
            std::erase_if(roots, [&](const Ref<Pack>& p) {
                return sameText(p->shared->name(), piece.name) && physics::squared(p->body->place.position - at) <= 3.0 / 1024;  // one step of the grid each way
            });
        }
        if (race) add({Model::Pillar, -2313, -1211, -43, 0x22b59376u, true});
    } else {
        if (race) std::erase_if(roots, [](const Ref<Pack>& p) { return sameText(p->shared->name(), "rhJG3pillar"); });
        for (const auto& change : kOriginal)
            if (race || !change.race) add(change);
    }
}

}  // namespace

void templeScenery(World& world, const pita::Level& file, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    additions(world, file, later, world.setup.mode == pita::GameMode::Race);
    for (const auto& pack : world.level->packs) {
        const auto& name = pack->shared->name();
        auto pose = pack->body->place;
        if (sameText(name, "cfFireHack0")) {
            pose.position.z += later ? -3 : 3;
        } else if (sameText(name, "cfJG3KAltar")) {
            if (later) contacts(*pack, kDeck, {40}, 0.125);
            else contacts(*pack, kAltar, {17, 21, 17, 17, 17, 14, 7}, 0.125);
            if (!ps2) pose.position.y += later ? -0.03125 : 0.03125;
        } else if (sameText(name, "cfJG3KRamp")) {
            if (later) contacts(*pack, kSlope, {6}, 0.25);
            else contacts(*pack, kRamp, {16}, 0.125);
            if (!ps2 && pose.position.y < 0 && (later || world.setup.mode != pita::GameMode::Race))
                pose.position.y += later ? -0.03125 : 0.03125;
        } else if (!ps2 && (sameText(name, "cfJG3treeb") || sameText(name, "cfJGFbushA") || sameText(name, "dwJGFbushA0") ||
                             sameText(name, "jhJG3FlameFissureFlame") || lowerText(name).starts_with("cfjg3fmossrock") || sameText(name, "dwJG3FlameFissureFlame"))) {
            matchTurns(*pack, kTurns, later);
            continue;
        } else continue;
        pack->setPlace(pose, false);
    }
}

}  // namespace rerun::world
