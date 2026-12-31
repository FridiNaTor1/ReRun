#include "world/match_bridge.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "data/disc.h"
#include "io/text.h"
#include "physics/soft_body.h"
#include "pita/arena_poses.h"
#include "world/world.h"

namespace rerun::world {
namespace {

// dwJG1RopeBridge0 slide anchors. The HD contacts use the same boards,
// with the x offsets below relative to each anchor rounded to 1/32.
constexpr float kBoards[] = {
    -35.6728096f, -34.1810379f, -32.6892662f, -31.1974945f, -29.7057209f, -28.2139473f,
    -26.7221737f, -25.2304001f, -23.7386265f, -22.3290939f, -20.9195614f, -19.5100288f,
    -18.1004982f, -16.6909676f, -15.2814369f, -13.8719063f, -12.4623756f, -11.052845f,
    -9.64331436f, -8.23378372f, -6.82425308f, -5.41472244f, -4.0051918f, -2.59566116f,
    -1.18613052f, 0.223400116f, 1.63293076f, 3.0424614f, 4.45199203f, 5.86152267f,
    7.27105331f, 8.68058395f, 10.0901146f, 11.4996452f, 12.9091759f, 14.3187065f,
    15.7282372f, 17.1377678f, 18.5472984f, 19.9568291f, 21.3663597f, 22.7758904f,
    24.185421f, 25.5949516f, 27.0044823f, 28.3836956f, 29.7629089f, 31.1421223f,
    32.5213356f, 33.9005508f, 35.2797661f, 36.6589813f, 38.0381966f, 39.4174118f,
};
constexpr int16_t kProfiles[][8] = {
    {-17, 136, -16, -98, 17, -100, 17, 137},
    {-16, -100, 16, -100, 16, 137, -16, 138},
    {-17, 136, -17, -98, 16, -100, 16, 137},
    {-17, 136, -17, -98, 17, -100, 16, 137},
    {-17, 136, -17, -98, 18, -99, 18, 136},
    {-17, 136, -16, -98, 18, -99, 18, 136},
    {-17, 136, -16, -98, 19, -99, 18, 136},
    {-18, 136, -17, -98, 18, -99, 17, 136},
    {-17, 136, -17, -98, 18, -99, 17, 136},
    {-17, 136, -17, -98, 17, -99, 17, 136},
    {-18, 136, -18, -98, 17, -99, 17, 136},
    {-18, 136, -17, -98, 17, -99, 17, 136},
    {-19, 136, -18, -98, 17, -99, 16, 136},
    {-18, 136, -18, -98, 17, -99, 16, 136},
    {-18, 136, 17, 136, 16, -100, -16, -100},
    {-18, 136, -17, -98, 16, -100, 16, 137},
    {-17, -100, 15, -100, 15, 137, -17, 138},
    {-18, 136, -18, -98, 15, -100, 15, 137},
    {-16, -100, 16, -100, 15, 137, -17, 138},
    {-18, 136, -18, -98, 16, -100, 15, 137},
    {-15, -100, 17, -100, 16, 137, -16, 138},
    {-15, -100, 17, -100, 17, 137, -15, 138},
    {-15, -100, 16, -100, 16, 137, -16, 138},
    {17, -99, 16, 136, -17, 138, -17, -100},
    {-16, -100, 15, -100, 15, 137, -17, 138},
};
constexpr uint8_t kProfile[] = {
    21, 20, 20, 22, 21, 20, 20, 1, 0, 0, 1, 2, 3, 3, 4, 4, 4, 5,
    6, 7, 8, 4, 4, 4, 4, 9, 10, 11, 7, 12, 13, 10, 10, 10, 10, 10,
    14, 15, 16, 17, 17, 18, 19, 19, 19, 19, 1, 23, 24, 18, 18, 18, 18, 1,
};

constexpr size_t kCount = std::size(kBoards);
constexpr size_t kFrames = 2 + 2 * kCount;
constexpr float kMiddle = 0.583614349f, kHeight = 0.112607762f;

size_t board(float x) {
    return static_cast<size_t>(std::ranges::min_element(kBoards, {}, [x](float v) { return std::abs(x - v); }) - kBoards);
}

// Both later meshes have eight corners per board, in a different order
// from the joints. Express each in the frame that turns with the plank.
uint8_t local(Vec3& point) {
    const auto index = board(point[0]);
    point = {point[0] - kBoards[index], kHeight - point[2], point[1] - kMiddle};
    return static_cast<uint8_t>(3 + index * 2);
}

void bindBoards(pita::Mesh& mesh) {
    for (auto& vertex : mesh.vertices) {
        vertex.frame = local(vertex.position);
        const auto n = vertex.normal;
        vertex.normal = {n[0], static_cast<int16_t>(-n[2]), n[1]};
    }
    for (auto& part : mesh.parts) part.frameBegin = 3, part.frameEnd = kFrames;
    for (auto& outline : mesh.outlines) {
        if (outline.positions.empty()) continue;
        auto& points = outline.positions;
        std::vector<uint16_t> indices(points.size()), moved(points.size());
        std::iota(indices.begin(), indices.end(), 0);
        std::ranges::stable_sort(indices, {}, [&](uint16_t i) { return board(points[i][0]); });
        outline.frameCounts.assign(kFrames, 0);
        std::vector<Vec3> sorted;
        for (const auto i : indices) {
            moved[i] = static_cast<uint16_t>(sorted.size());
            sorted.push_back(points[i]);
            ++outline.frameCounts[local(sorted.back())];
        }
        points = std::move(sorted);
        for (auto& edge : outline.edges)
            for (size_t i = 0; i < 2; ++i) edge.index[i] = moved.at(edge.index[i]);
        for (auto& face : outline.faces)
            for (size_t i = 0; i < 3; ++i) face.index[i] = moved.at(face.index[i]);
    }
}

// Transfer the later deck contacts to the hinges. Each slide and
// hinge has the mass and inertia of the existing root.
void moving(pita::Pack& rig) {
    for (auto& object : rig.objects)
        if (object.mesh) bindBoards(*object.mesh);
    const auto root = rig.frames.at(0).object;
    auto& values = rig.objects.at(root).values;
    const auto forms = std::ranges::find(values, 0x0c, &pita::Value::offset);
    if (forms == values.end()) throw FormatError("missing JG1 contact list");
    auto& list = std::get<pita::References>(forms->data);
    const auto shapes = std::exchange(list, {});
    rig.keepEngine();
    if (shapes.size() != kCount || rig.frames.size() != 1) throw FormatError("unexpected JG1 bridge shape count");
    for (size_t i = 1; i < kFrames; ++i) {
        const bool hinge = i > 1 && i % 2;
        const auto& base = rig.objects.at(root);
        pita::Object object;
        object.info = base.info;
        object.values = std::vector<pita::Value>(base.values);
        if (hinge) {
            auto& form = *std::ranges::find(object.values, 0x0c, &pita::Value::offset);
            form.data = pita::References{shapes.at(i / 2 - 1)};
        }
        auto frame = rig.frames.front();
        frame.object = static_cast<uint32_t>(rig.objects.size());
        frame.parent = static_cast<uint8_t>(i == 1 ? 0 : hinge ? i - 1 : 1);
        if (i > 1) {
            frame.motion = static_cast<uint8_t>(hinge ? physics::JointKind::Hinge : physics::JointKind::Slide);
            // On the two central boards the vertical offset is in the slide.
            const bool central = i / 2 == 26 || i / 2 == 27;
            if (hinge) {
                frame.rest.position = {0, 0, central ? 0 : kHeight};
                frame.rest.rotation = {0.70710677f, -0.70710677f, 0, 0};
            } else frame.rest.position = {kBoards[i / 2 - 1], kMiddle, central ? kHeight : 0};
        }
        rig.objects.push_back(std::move(object));
        rig.frames.push_back(std::move(frame));
    }
}

Vec3 onDeck(size_t frame, Vec3 point) {
    if (frame < 3 || frame >= kFrames || frame % 2 == 0) throw FormatError("unexpected JG1 plank frame");
    return {point[0] + kBoards[frame / 2 - 1], point[2] + kMiddle, kHeight - point[1]};
}

// The later deck and all its contacts bend together on one frame.
void curved(pita::Pack& rig) {
    if (rig.frames.size() != kFrames) throw FormatError("unexpected JG1 plank count");
    for (auto& object : rig.objects) {
        if (!object.mesh) continue;
        auto& mesh = *object.mesh;
        for (auto& v : mesh.vertices) {
            v.position = onDeck(v.frame, v.position);
            v.frame = 0;
            const auto n = v.normal;
            v.normal = {n[0], n[2], static_cast<int16_t>(-n[1])};
        }
        for (auto& part : mesh.parts) part.frameBegin = 0, part.frameEnd = 1;
        for (auto& outline : mesh.outlines) {
            if (outline.positions.empty()) continue;
            size_t at = 0;
            for (size_t i = 0; i < outline.frameCounts.size(); ++i)
                for (size_t j = 0; j < outline.frameCounts[i]; ++j) {
                    auto& point = outline.positions.at(at++);
                    point = onDeck(i, point);
                }
            outline.frameCounts.assign(1, static_cast<uint32_t>(at));
        }
    }
    auto& values = rig.objects.at(rig.frames.front().object).values;
    const auto fields = std::ranges::find(values, 0x14, &pita::Value::offset);
    const auto forms = std::ranges::find(values, 0x0c, &pita::Value::offset);
    if (fields == values.end() || forms == values.end()) throw FormatError("missing JG1 frame fields");
    auto& bytes = std::get<std::vector<uint8_t>>(fields->data);
    bytes.at(0x2f - 0x14) = physics::SoftForm::Curved;
    bytes.at(0x30 - 0x14) = 222;
    auto& list = std::get<pita::References>(forms->data);
    for (size_t i = 3; i < kFrames; i += 2)
        list.push_back(rig.objects.at(rig.frames[i].object).references(0x0c).at(0));
    rig.frames.resize(1);
}

Ref<Pack> bridge(World& world, const pita::Level& file, const Pack& source, bool later) {
    const auto& data = source.shared->data;
    const auto item = std::ranges::find(file.instances, &data, &pita::Instance::pack);
    const auto bytes = world.data().file(later ? "rtd/dwJG1RopeBridge0.drp" : "rtd/dwJG1RopeBridge3.drp");
    if (!bytes || item == file.instances.end()) throw FormatError("missing JG1 bridge");
    auto rig = std::make_shared<pita::Pack>(pita::readPack(*bytes, data.layout));
    if (later) curved(*rig);
    else moving(*rig);
    rig->functions.resize(1);  // retain the local bridge sound only
    pita::Level one;
    auto& instance = one.instances.emplace_back(*item);
    instance.pack = rig.get();
    instance.firstObject = 0;
    instance.motions.resize(rig->frames.size());
    const auto append = [&](size_t relative) {
        one.objects.push_back(file.objects.at(item->firstObject + relative));
        one.objects.back().instance = 0;
    };
    append(0);
    for (size_t i = 0; i < rig->frames.size(); ++i) append(1), append(2);
    append(1 + 2 * data.frames.size());
    std::vector<Ref<Pack>> made;
    world.make(one, made);
    auto pack = made.at(0);
    pack->shared->shape = rig;
    if (later) addBridgeBend(*pack);
    else addRopeBridge(*pack);
    return pack;
}

// At each end HD joins three hulls into one. All ten of the retained
// corners are present in the original. Restore the others by offsets
// in the same grid as the deck.
void platform(World& world, Pack& pack, bool later, bool ps2) {
    auto& root = *pack.root().body;
    std::vector<physics::V3> points;
    const auto& source = pack.body->body->shapes;
    if (source.size() != (later ? 3u : 1u)) return;
    for (const auto& shape : source)
        points.insert(points.end(), shape.points.begin(), shape.points.end());
    if (points.size() != (later ? 27u : 10u)) return;
    std::vector<physics::Shape> result(later ? 1 : 3, source.front());
    for (auto& s : result) s.points.clear();
    if (later) {
        for (size_t i : {2, 7, 4, 18, 10, 1, 6, 5, 9, 19}) result.front().points.push_back(points[i]);
    } else {
        struct Corner { uint8_t index; int8_t x, y, z; };
        constexpr Corner restore[] = {
            {5, 0, 0, -8}, {5, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, -8}, {2, 0, 0, 0}, {7, 0, 0, 0}, {6, 0, 0, 0}, {1, 0, 0, 0},
            {8, 0, -15, 0}, {8, 0, 0, 0}, {4, 0, 0, 0}, {4, -7, -13, 6}, {8, -10, -20, 10},
            {7, -12, -31, 1}, {7, -12, -12, 1}, {7, -48, -12, 1}, {7, -48, -31, 1},
            {3, -10, 5, 10}, {3, 0, 0, 0}, {9, 0, 0, 0}, {9, -7, 12, 7}, {3, -10, 20, 10},
            {2, -48, 33, 1}, {2, -48, 15, 1}, {2, -23, 9, 1}, {2, -8, 24, 1}, {2, -23, 39, 1},
        };
        for (size_t i = 0; i < std::size(restore); ++i) {
            const auto& c = restore[i];
            auto& shape = result[i < 8 ? 0 : i < 17 ? 1 : 2];
            shape.points.push_back(points[c.index] + physics::V3{c.x / 32.0, c.y / 32.0, c.z / 32.0});
        }
    }
    auto pose = pack.body->place;
    if (pose.position.x < 0) pose.turn = physics::Q4(pita::arenaTurn(later ? 0x0f800000u : 0x0fa00000u, later));
    else if (!ps2) pose.position.y += later ? -0.03125 : 0.03125;
    pack.setPlace(pose, false);
    world.space->reshape(root, std::move(result));
}

}  // namespace

void deckContacts(physics::PackData& body) {
    if (body.shapes.size() != kCount || body.frames.size() != 1) return;
    for (size_t i = 0; i < kCount; ++i) {
        auto& shape = body.shapes[i];
        shape.flags = 164;
        shape.radius = 0.25;
        const auto& profile = kProfiles[kProfile[i]];
        const auto base = std::round(kBoards[i] * 32.0);
        shape.points.clear();
        for (size_t k = 0; k < 8; k += 2)
            shape.points.push_back({(base + profile[k]) / 32, profile[k + 1] / 32.0, 0});
    }
}

void plankJoints(physics::PackData& body) {
    if (body.frames.size() != kFrames || body.shapes.size() != kCount) return;
    for (size_t i = 0; i < kFrames; ++i) {
        auto& f = body.frames[i];
        f.fixedPlace = static_cast<uint8_t>(i);
        f.flags = i < 2 ? 66 : 82;
        if (i < 2) continue;
        if (i % 2 == 0) {
            f.gravity = 0;
            f.ends[2] = {-1000, 1000};
        } else {
            f.spring = 10.5;
            f.gain = 19.5;
        }
    }
    for (auto& shape : body.shapes) {
        shape.flags = 132;
        shape.radius = 0.125;
        shape.points.clear();
        constexpr int8_t corners[][3] = {
            {16, 2, 119}, {-18, 1, 118}, {-16, 2, -119}, {18, 1, -118},
            {17, -2, 118}, {-16, -1, 119}, {-17, -2, -118}, {16, -1, -119},
        };
        for (const auto& c : corners) shape.points.push_back({c[0] / 32.0, c[1] / 32.0, c[2] / 32.0});
    }
}

void matchBridge(World& world, const pita::Level& file, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    for (auto& p : world.level->packs) {
        const auto& name = p->shared->name();
        if (sameText(name, "jhJG1RopeBridgePlatform")) {
            platform(world, *p, later, ps2);
            continue;
        }
        if (!sameText(name, later ? "dwJG1RopeBridge0" : "dwJG1RopeBridge3")) continue;
        auto pose = p->body->place;
        if (!ps2) pose.position += physics::V3{0, 1, 1} * (later ? -0.03125 : 0.03125);
        pose.turn = physics::Q4(pita::arenaTurn(later ? 0x0f400000u : 0x0f600000u, later));
        p = bridge(world, file, *p, later);
        p->setPlace(pose, false);
    }
}

}  // namespace rerun::world
