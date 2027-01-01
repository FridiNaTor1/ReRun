#include "view/scene.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <deque>
#include <cstddef>
#include <cstring>

#include "data/weapon_signs.h"
#include "io/text.h"
#include "pita/parts.h"
#include "physics/soft_body.h"
#include "view/shading.h"
#include "view/shadow_shape.h"

namespace rerun::view {
namespace {

constexpr uint32_t kMeshVertex[] = {
#include "mesh.vert.inc"
};
constexpr uint32_t kMeshBentVertex[] = {
#include "mesh_bent.vert.inc"
};
constexpr uint32_t kMeshFragment[] = {
#include "mesh.frag.inc"
};
constexpr uint32_t kMeshSolid[] = {
#include "mesh_solid.frag.inc"
};
constexpr uint32_t kOutlineVertex[] = {
#include "outline.vert.inc"
};
constexpr uint32_t kOutlineBentVertex[] = {
#include "outline_bent.vert.inc"
};
constexpr uint32_t kOutlineFragment[] = {
#include "outline.frag.inc"
};
constexpr uint32_t kOutlineSolid[] = {
#include "outline_solid.frag.inc"
};
constexpr uint32_t kShadowVertex[] = {
#include "shadow.vert.inc"
};
constexpr uint32_t kShadowBentVertex[] = {
#include "shadow_bent.vert.inc"
};
constexpr uint32_t kShadowFragment[] = {
#include "shadow.frag.inc"
};
constexpr uint32_t kShadowSolid[] = {
#include "shadow_solid.frag.inc"
};
constexpr uint32_t kDarkenVertex[] = {
#include "darken.vert.inc"
};

constexpr size_t kMostFrames = 128;            // the shaders' Bones; the largest pack of the disc has 110
constexpr float kWidestOutline = 3.0f;         // g_dxMaximumSilouetteWidth
constexpr float kOutlineLoss = 2.875f;         // 0x1178c0: from `kOutlineFrom` on it gets thinner by so much
constexpr float kOutlineFrom = 8.0f;
constexpr float kOutlineEnd = 0.625f;          // of the distance where the thing itself ends (0x129df0)
constexpr float kHDShadowEnd = 0.375f;         // 0x1bdb2c, 0x1bdc84
constexpr float kHDOutlineEnd = 0.5f;          // 0x1bdb54, 0x1bdd38
constexpr float kOutlineUnit = 1.0f / 640.0f;  // 0x135400
constexpr float kOwnLight = 90.0f / 255.0f;    // 0x123b10: of a lit thing's own light, so much is added to the ramp
constexpr float kFlameGoes = 0.384f;          // 0x27b390 + 0x27b38c
constexpr float kUnlitLess = 0.125f;           // 0x2a303c: taken from what is not lit
constexpr int kCoarsest = 7;                   // 0x2a2ef4
constexpr float kRampShadowDepth = 90.0f / 128.0f;  // of a lit one, times the ramp's alpha (0x16d300): its dark side gets no darker
constexpr float kPlasticShadow = 160.0f / 90.0f;  // 0x15fcb0: shadows are darker by so much
constexpr float kUsualShadow = 16;
constexpr uint32_t kNoShadow = 0x10000000;     // of a mesh (0x115c50)
constexpr uint8_t kFilmKey = 0xfe;
constexpr uint8_t kBurnKey = 0xfc;
constexpr uint8_t kEndKey = 0xff;              // among the frames of a thing (kMostFrames)
constexpr float kFilmLeap = 0.1f;              // seconds: a film that goes farther in a step was put there

using Row = std::array<float, 4>;
struct ViewBlock {
    std::array<float, 16> rows;
    Row eye, light, outline;
};
struct FilmBlock {
    Row film, middle{}, plane{}, along{};  // the last three of a thing on fire
};
struct LookBlock {
    Row colour;
    std::array<float, 4> mode{};  // lit (2: on fire, 3: ash), with a picture, mixed with what is behind it, steps of fading
    Row plain{1, 1, 1, 1};        // in place of a picture
    std::array<float, 4> shine{};  // reflected light, reflected light times colour, PS2 vertex light divisor, HD ramp product
    std::array<float, 4> pencil{};  // how it is drawn (PencilWay), 0: with colours; PencilGrey
};
enum PencilWay : uint8_t { InLight = 1, Strokes, Grey, Plain };
struct ShadowVertex {
    std::array<Vec3, 4> position;  // of an edge and the third corners of its faces, or of a face
    std::array<uint8_t, 4> bone, kind;
};
static_assert(sizeof(ShadowVertex) == 56);
struct ShadowBlock {
    Row end, times;  // the point; as FilmBlock, the last one steps of fading
};
struct OutlineBlock {
    Row colour, width;
};

struct ModelVertex {
    Vec3 position;
    std::array<int16_t, 4> normal;
    std::array<float, 2> uv;
    std::array<uint8_t, 4> bone;
};
static_assert(sizeof(ModelVertex) == 32);

// The frame of each position
std::vector<uint8_t> framesOf(const pita::MeshOutline& shape) {
    std::vector<uint8_t> frames;
    for (size_t f = 0; f < shape.frameCounts.size(); f++) frames.insert(frames.end(), shape.frameCounts[f], static_cast<uint8_t>(f));
    frames.resize(shape.positions.size());
    return frames;
}

std::array<int16_t, 4> packed(const Vec3& normal) {
    std::array<int16_t, 4> out{};
    for (size_t k = 0; k < 3; k++) out[k] = static_cast<int16_t>(std::lround(std::clamp(normal[k], -1.0f, 1.0f) * 32767.0f));
    return out;
}

std::vector<Row> boneRows(const std::vector<Transform>& frames) {
    std::vector<Row> rows;
    rows.reserve(frames.size() * 3);
    for (const Transform& t : frames)
        for (size_t i = 0; i < 3; i++) rows.push_back({t.axis[0][i], t.axis[1][i], t.axis[2][i], t.position[i]});
    return rows;
}

// The frames of a thing for the shaders (shaders/frames.glsl), and between two steps
uint32_t framesFor(const Posed& thing) {
    gpu::Device& device = gpu::Get();
    std::vector<Row> rows = boneRows(thing.frames);
    // Behind the rows of all frames: which bend each of them has, then the bends
    constexpr size_t kBendOf = kMostFrames * 3, kBends = kBendOf + kMostFrames / 4;
    static_assert(sizeof(Bend) == 27 * sizeof(Row));
    if (!thing.bends.empty()) {
        std::array<uint32_t, kMostFrames> of{};
        for (size_t i = 0; i < thing.bends.size(); i++) of.at(thing.bends[i].frame) = static_cast<uint32_t>(i + 1);
        rows.resize(kBends);
        std::memcpy(&rows[kBendOf], of.data(), sizeof of);
        for (const Bent& bent : thing.bends) rows.insert(rows.end(), bent.now.begin(), bent.now.end());
    }
    const uint32_t at = device.Uniform(rows.data(), rows.size() * sizeof(Row));
    gpu::Moving moving;
    if (thing.identity) {
        moving.kind = gpu::Moving::Rigid, moving.bytes = 3 * sizeof(Row);
        // Bends know their way themselves. What is stiff goes along with them, whatever the picture before showed
        uint32_t earlier = gpu::Moving::kNoIds;
        if (thing.before.size() == thing.frames.size()) {
            const std::vector<Row> then = boneRows(thing.before);
            earlier = device.FollowEarlier(then.data(), then.size() * sizeof(Row));
        }
        for (size_t i = 0; i < thing.frames.size(); i++) {
            if (earlier != gpu::Moving::kNoIds) moving.earlier = earlier + static_cast<uint32_t>(i * moving.bytes);
            moving.key = uint64_t{thing.identity} << 32 | uint64_t{thing.jumps & 0xffffffu} << 8 | i;
            moving.at = at + static_cast<uint32_t>(i * moving.bytes);
            moving.inputs = i < thing.axles.size() ? thing.axles[i] : 0;
            device.Follow(moving);
        }
    }
    // A frame often begins to bend in the middle of its way: the picture before had no bend to go on from, so the world tells it
    // Even a fixed pack like the later Jungle 1 bridge can change shape.
    moving = {};
    moving.kind = gpu::Moving::Bent;
    moving.bytes = sizeof(Bend);
    struct Before {
        Bend bend;
        std::array<Row, 6> axes;
    };
    for (size_t i = 0; i < thing.bends.size(); i++) {
        moving.at = at + static_cast<uint32_t>(kBends * sizeof(Row) + i * sizeof(Bend));
        const Bent& bent = thing.bends[i];
        moving.inputs = bent.frame < thing.axles.size() ? thing.axles[bent.frame] : 0;
        Before before{bent.before, {}};
        for (size_t k = 0; k < 3; k++)
            for (size_t j = 0; j < 3; j++) before.axes[k][j] = bent.axesBefore[j][k], before.axes[k + 3][j] = bent.axes[j][k];
        moving.before = device.Uniform(&before, sizeof before);
        device.Follow(moving);
    }
    return at;
}

// 0x129710
bool cameraIn(const std::vector<std::array<Vec3, 2>>& boxes, const Posed& thing, const Camera& camera) {
    const float margin = camera.nearest * 1.5f;
    for (size_t i = 0; i < boxes.size() && i < thing.frames.size(); i++) {
        const auto& [middle, half] = boxes[i];
        const Vec3 way = camera.place.position - thing.frames[i].position;
        bool in = half[0] >= 0;
        for (size_t k = 0; k < 3; k++) in = in && std::abs(dot(way, thing.frames[i].axis[k]) - middle[k]) < margin + half[k];
        if (in) return true;
    }
    return false;
}

// 0x115df0: whether the camera's near side may be in the shadow of a thing, a capsule from its middle to the shadow's end
bool inShadow(const Posed& thing, const Vec3& end, const Camera& camera) {
    const float radius = length(thing.half);
    const auto seen = [&](const Vec3& p) {
        const Vec3 way = p - camera.place.position;
        return Vec3{dot(way, camera.place.axis[0]), dot(way, camera.place.axis[1]), dot(way, camera.place.axis[2])};
    };
    const Vec3 from = seen(thing.middle), to = seen(end);
    const float before = from[2] - camera.nearest;
    if (std::abs(before) < radius) return true;
    if ((before > 0) == (to[2] - camera.nearest > 0)) return false;
    const Vec3 way = normalized(to - from), eye = Vec3{0, 0, camera.nearest} - from;
    const float along = dot(eye, way), reach = camera.nearest * 1.4142135f + radius;
    return reach * reach > dot(eye, eye) - along * along;
}

}  // namespace

Posed pose(const pita::Pack& pack, const Transform& place) {
    std::vector<Transform> frames;
    for (const pita::Frame& frame : pack.frames) {
        // The first one is the root, at the place of the instance. Parents come before their children
        const bool root = frame.parent == pita::Frame::kNoParent || frame.parent >= frames.size();
        frames.push_back(root ? place : frames[frame.parent] * Transform::from(frame.rest.position, frame.rest.rotation));
    }
    if (frames.empty()) frames.push_back(place);
    return poseFrames(pack, std::move(frames));
}

Posed poseFrames(const pita::Pack& whole, std::vector<Transform> frames, std::vector<Bent> bends) {
    const pita::Pack& pack = whole.shown ? *whole.shown : whole;
    Posed out;
    out.pack = &pack;
    out.frames = std::move(frames), out.bends = std::move(bends);
    out.middle = out.shadowFrom = out.frames.at(0).position;
    if (pack.mesh && !pack.mesh->vertices.empty()) {  // (all of them have about the same size)
        Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
        std::vector<const Bend*> bent(out.frames.size());
        for (const Bent& b : out.bends) bent.at(b.frame) = &b.now;
        for (const pita::Vertex& v : pack.mesh->vertices) {
            const size_t frame = std::min<size_t>(v.frame, out.frames.size() - 1);
            const Vec3 p = bent[frame] ? bentPlace(*bent[frame], v.position) : out.frames[frame](v.position);
            for (size_t i = 0; i < 3; i++) low[i] = std::min(low[i], p[i]), high[i] = std::max(high[i], p[i]);
        }
        out.middle = (low + high) * 0.5f;
        out.half = (high - low) * 0.5f;
    }
    return out;
}

std::vector<Posed> pose(const pita::Level& level) {
    std::vector<Posed> out;
    for (const pita::Instance& instance : level.instances) {
        Transform place = Transform::from(instance.pose.position, instance.pose.rotation);
        if (instance.parent != pita::kNothing) {
            const Posed& parent = out.at(instance.parent);
            place = parent.frames.at(std::min<size_t>(instance.parentFrame, parent.frames.size() - 1)) * place;
        }
        out.push_back(pose(*instance.pack, place));
        if (instance.parent != pita::kNothing) out.back().shadowFrom = out[instance.parent].shadowFrom;
    }
    return out;
}

physics::Pose turnedToEye(const world::SeenFacing& facing, const physics::V3& at, const physics::V3& eye) {
    physics::V3 way = eye - at;
    normalize(way);
    physics::Pose out{at, physics::along(way)};
    turnAbout(out.turn, 0, facing.roll);
    if (facing.forward != 0) {
        const physics::f32 y = way.y * facing.forward, z = way.z * facing.forward;
        out.position = {way.x * facing.forward + facing.middle.x, y + facing.middle.y, z + facing.middle.z};
    }
    return out;
}

namespace {

// The thing as this view has it. To others it is another one: each has its own way between two steps
Posed facingEye(const Posed& thing, const Camera& camera) {
    Posed out = thing;
    const Transform from = thing.frames[0];
    const physics::Pose pose = turnedToEye(*thing.facing, from.position, camera.place.position);
    const Transform to = Transform::from(pose.position, pose.turn);
    const auto beside = [&](const Vec3& v) { return to.turn({dot(v, from.axis[0]), dot(v, from.axis[1]), dot(v, from.axis[2])}); };
    for (Transform& frame : out.frames) {
        frame.position = to.position + beside(frame.position - from.position);
        for (Vec3& axis : frame.axis) axis = beside(axis);
    }
    out.before.clear();
    for (Bent& bent : out.bends) {
        bent.now = moved(bent.now, from, to), bent.before = moved(bent.before, from, to);
        for (std::array<Vec3, 3>* axes : {&bent.axes, &bent.axesBefore})
            for (Vec3& axis : *axes) axis = beside(axis);
    }
    out.identity = 0x80000000u | (((thing.number * 0x9e3779b1u) ^ static_cast<uint32_t>(camera.view + 1)) & 0x7fffffffu);
    return out;
}

}  // namespace

float valueOf(uint32_t bits, const Posed& thing, const Scene::Look& look) {
    const uint32_t signal = pita::signalNumber(bits);
    if (signal == 15 && thing.ball && thing.ball->fifteen) return *thing.ball->fifteen;
    return signal && signal <= thing.signals.size() ? thing.signals[signal - 1] : worldValue(bits, look);
}

float worldValue(uint32_t bits, const Scene::Look& look) {
    const uint32_t signal = pita::signalNumber(bits);
    if (!signal) return std::bit_cast<float>(bits);
    return signal - 12 < look.signals.size() ? look.signals[signal - 12] : 0.0f;
}

gpu::Sampler samplerOf(const pita::TextureLook& look) {
    constexpr gpu::Address kAddress[] = {gpu::Address::Wrap, gpu::Address::Clamp, gpu::Address::Mirror, gpu::Address::Border};
    gpu::Sampler sampler;
    sampler.u = kAddress[look.addressU()], sampler.v = kAddress[look.addressV()];
    if (look.noSmallerSizes()) sampler.mip = gpu::Filter::None;
    return sampler;
}

gpu::Handle uploadPicture(const Image& image, const std::string& name) {
    gpu::TextureInfo info;
    info.width = static_cast<int>(image.width());
    info.height = static_cast<int>(image.height());
    info.levels = 0;
    std::vector<uint8_t> pixels;
    for (const ImageLevel& level : image.levels) {  // as long as the sizes go on by halves
        if (static_cast<int>(level.width) != std::max(1, info.width >> info.levels) ||
            static_cast<int>(level.height) != std::max(1, info.height >> info.levels))
            break;
        pixels.insert(pixels.end(), level.rgba.begin(), level.rgba.end());
        info.levels++;
    }
    // A greyscale picture and its alpha fit in 16 bits without rounding, including all mip levels.
    size_t i = 0;
    while (i + 3 < pixels.size() && pixels[i] == pixels[i + 1] && pixels[i] == pixels[i + 2]) i += 4;
    if (i == pixels.size()) {
        for (size_t p = 0; p < i; p += 4) {
            pixels[p / 2] = pixels[p];
            pixels[p / 2 + 1] = pixels[p + 3];
        }
        info.format = gpu::Format::GreyAlpha8;
    }
    return gpu::Get().CreateTexture(info, pixels.data(), name);
}

void Scene::destroy(const Model& model) {
    for (const gpu::Handle buffer : {model.vertices, model.indices, model.outlineVertices, model.outlineIndices, model.shadow})
        if (buffer) gpu::Get().DestroyBuffer(buffer);
}

void Scene::keep(std::span<const std::shared_ptr<const pita::Pack>> made) {
    for (const auto& pack : made_) {
        if (std::ranges::find(made, pack) != made.end()) continue;
        rootBoxes_.erase(pack.get());
        for (const pita::Mesh* mesh : pack->meshes)
            if (const auto at = models_.find(mesh); at != models_.end()) {
                destroy(at->second);
                models_.erase(at);
            }
    }
    made_.assign(made.begin(), made.end());
}

void Scene::forget() {
    gpu::Device& device = gpu::Get();
    for (const auto& [mesh, model] : models_) destroy(model);
    for (const auto& [name, texture] : textures_)
        if (texture) device.DestroyTexture(texture);
    models_.clear();
    rootBoxes_.clear();
    made_.clear();
    textures_.clear();
    missing_ = 0;
    for (auto& things : around_) things.clear();
}

void Scene::use(const LevelData& data) {
    forget();
    data_ = &data;
}

Scene::~Scene() {
    forget();
    gpu::Get().DestroyTexture(ramp_);
    gpu::Get().DestroyTexture(plasticRamp_);
    gpu::Get().DestroyTexture(hdRamp_);
    gpu::Get().DestroyTexture(hdPlasticRamp_);
    gpu::Get().DestroyTexture(directions_);
    gpu::Get().DestroyTexture(white_);
}

Scene::Scene(const Disc& disc) {
    const auto ramp = [](const Disc& source, bool plastic, bool hd) {
        if (source.layout() == pita::Layout::Overdrive || source.gameCube() || (hd && source.layout() != pita::Layout::HD))
            return shadingRamp(plastic, hd);
        const char* name = plastic ? "shaders\\StaticShadeReal.tga" : "shaders\\StaticShadeAlpha.tga";
        const auto data = source.setting(name);
        if (data.empty()) throw FormatError(std::string("missing shading ramp in this edition: ") + name);
        return readTga(data);
    };
    ramp_ = uploadPicture(ramp(disc, false, false), "ramp");
    plasticRamp_ = uploadPicture(ramp(disc, true, false), "ramp of plastic");
    if (disc.layout() != pita::Layout::HD) {
        const Disc& source = disc.later() ? *disc.later() : disc;
        hdRamp_ = uploadPicture(ramp(source, false, true), "HD ramp");
        hdPlasticRamp_ = uploadPicture(ramp(source, true, true), "HD ramp of plastic");
    }
    directions_ = makePencilDirections();
    Image white;
    white.levels.push_back({1, 1, {255, 255, 255, 255}});
    white_ = uploadPicture(white, "white");

    gpu::Device& device = gpu::Get();
    const auto programs = [&]<size_t N>(gpu::ProgramInfo info, const uint32_t (&solid)[N]) {
        const gpu::Handle holes = info.later = device.CreateProgram(info);
        info.fragment = solid, info.fragmentBytes = sizeof solid;
        return std::array{device.CreateProgram(info), holes};
    };
    gpu::ProgramInfo mesh;
    mesh.name = "mesh";
    mesh.vertex = kMeshVertex, mesh.vertexBytes = sizeof kMeshVertex;
    mesh.fragment = kMeshFragment, mesh.fragmentBytes = sizeof kMeshFragment;
    mesh.inputs = {gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::Integer, gpu::Missing::Zero, gpu::Missing::Zero};
    mesh_.still = programs(mesh, kMeshSolid);
    gpu::ProgramInfo outline = mesh;
    outline.name = "outline";
    outline.vertex = kOutlineVertex, outline.vertexBytes = sizeof kOutlineVertex;
    outline.fragment = kOutlineFragment, outline.fragmentBytes = sizeof kOutlineFragment;
    outline_.still = programs(outline, kOutlineSolid);
    mesh.name = "bent mesh", mesh.vertex = kMeshBentVertex, mesh.vertexBytes = sizeof kMeshBentVertex;
    mesh_.bent = programs(mesh, kMeshSolid);
    outline.name = "bent outline", outline.vertex = kOutlineBentVertex, outline.vertexBytes = sizeof kOutlineBentVertex;
    outline_.bent = programs(outline, kOutlineSolid);
    gpu::VertexLayout layout;
    layout.stride = {sizeof(ModelVertex), 0};
    layout.Add(0, 0, gpu::Attribute::Float3, offsetof(ModelVertex, position));
    layout.Add(1, 0, gpu::Attribute::Snorm16x4, offsetof(ModelVertex, normal));
    layout.Add(2, 0, gpu::Attribute::Float2, offsetof(ModelVertex, uv));
    layout.Add(3, 0, gpu::Attribute::Uint8x4, offsetof(ModelVertex, bone));
    layout_ = device.Layout(layout);
    layout.stride[1] = sizeof(ModelVertex);
    layout.Add(4, 1, gpu::Attribute::Float3, offsetof(ModelVertex, position));
    layout.Add(5, 1, gpu::Attribute::Snorm16x4, offsetof(ModelVertex, normal));
    filmLayout_ = device.Layout(layout);

    gpu::ProgramInfo shadow;
    shadow.name = "shadow";
    shadow.vertex = kShadowVertex, shadow.vertexBytes = sizeof kShadowVertex;
    shadow.fragment = kShadowFragment, shadow.fragmentBytes = sizeof kShadowFragment;
    shadow.inputs = {gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::Integer, gpu::Missing::Integer,
                     gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::Zero, gpu::Missing::Zero};
    shadow_.still = programs(shadow, kShadowSolid);
    shadow.name = "bent shadow", shadow.vertex = kShadowBentVertex, shadow.vertexBytes = sizeof kShadowBentVertex;
    shadow_.bent = programs(shadow, kShadowSolid);
    layout = {};
    layout.stride = {sizeof(ShadowVertex), 0};
    for (int i = 0; i < 4; i++) layout.Add(i, 0, gpu::Attribute::Float3, i * 12);
    layout.Add(4, 0, gpu::Attribute::Uint8x4, offsetof(ShadowVertex, bone));
    layout.Add(5, 0, gpu::Attribute::Uint8x4, offsetof(ShadowVertex, kind));
    shadowLayout_ = device.Layout(layout);
    layout.stride[1] = sizeof(ShadowVertex);
    for (int i = 0; i < 4; i++) layout.Add(6 + i, 1, gpu::Attribute::Float3, i * 12);
    shadowFilmLayout_ = device.Layout(layout);
    gpu::ProgramInfo darken = shadow;
    darken.name = "darken";
    darken.vertex = kDarkenVertex, darken.vertexBytes = sizeof kDarkenVertex;
    darken.inputs = {gpu::Missing::Zero};
    darken.fragment = kShadowSolid, darken.fragmentBytes = sizeof kShadowSolid;
    darken_ = device.CreateProgram(darken);
    layout = {};
    layout.stride = {8, 0};
    layout.Add(0, 0, gpu::Attribute::Float2, 0);
    darkenLayout_ = device.Layout(layout);
}

const Scene::RootBox& Scene::rootBox(const pita::Pack& pack) {
    const auto [at, fresh] = rootBoxes_.try_emplace(&pack);
    RootBox& box = at->second;
    if (fresh) {
        // HD 0x234e6c: the shared frame's picture box at rest. Pack
        // +1c is its furthest extent along any one axis (0x238400).
        const auto local = physics::pictureBox(pack, pack.frames.front());
        box.centre = local.centre;
        box.half = local.half;
        for (size_t i = 0; i < 3; ++i) box.extent = std::max(box.extent, std::abs(box.centre[i]) + box.half[i]);
    }
    return box;
}

void Scene::makeShadow(const pita::Pack& pack, const pita::Mesh& mesh, Model& out) {
    if (mesh.flags & kNoShadow) return;
    pita::MeshOutline generated;
    // The PS2's and the GameCube's meshes have joined places for their outlines only
    const bool make = pack.layout == pita::Layout::Overdrive || pack.gameCube;
    if (make) generated = shadowShape(mesh);
    const auto& shape = make ? generated : mesh.outlines[0];
    if (shape.faces.empty() || shape.positions.empty()) return;
    // 0x182160: what is larger than usual casts a longer one, unless its file says how long
    out.shadowLength = pack.shadowLength;
    if (out.shadowLength == kUsualShadow && !pack.frames.empty()) {
        const physics::V3 half = rootBox(pack).half;
        out.shadowLength = std::max(kUsualShadow, static_cast<float>((half.x + half.y + half.z) / 3) * 2);  // +4c (0x181d50)
    }
    const std::vector<uint8_t> frames = framesOf(shape);
    std::vector<ShadowVertex> vertices;
    vertices.reserve((shape.edges.size() + shape.faces.size()) * 3);
    const auto add = [&](const std::array<uint16_t, 4>& corners, bool lid, bool second) {
        ShadowVertex v;
        for (size_t i = 0; i < 4; i++) v.position[i] = shape.positions.at(corners[i]), v.bone[i] = frames.at(corners[i]);
        for (uint8_t corner = 0; corner < 3; corner++) {
            v.kind = {corner, lid, second, 0};
            vertices.push_back(v);
        }
    };
    // The corner of a face that is not on the edge
    const auto third = [&](uint16_t face, uint16_t a, uint16_t b) {
        const std::array<uint16_t, 4>& corners = shape.faces.at(face - 1u).index;
        for (size_t i = 0; i < 3; i++)
            if (corners[i] != a && corners[i] != b) return corners[i];
        return a;
    };
    for (const pita::OutlineEdge& edge : shape.edges) {
        const auto [a, b, first, second] = edge.index;
        add({a, b, third(first, a, b), second ? third(second, a, b) : a}, false, second != 0);
    }
    out.walls = static_cast<uint32_t>(vertices.size());
    for (const pita::OutlineEdge& face : shape.faces) add({face.index[0], face.index[1], face.index[2], face.index[0]}, true, false);
    out.lids = static_cast<uint32_t>(vertices.size()) - out.walls;
    out.shadow = gpu::Get().CreateBuffer(vertices.data(), vertices.size() * sizeof(ShadowVertex), false);
}

gpu::Handle Scene::texture(const std::string& name) {
    const auto [at, isNew] = textures_.try_emplace(lowerText(name), 0);
    if (isNew) {
        if (const auto image = data_->texture(name)) {
            at->second = uploadPicture(*image, name);
            if (!image->hasAlpha) whole_.insert(at->second);
        } else missing_++;
    }
    return at->second;
}

// 0x11e270: each joined position gets a normal from its faces, by their angle there. A face on the back of an open sheet
// pushes away from itself and from its two sides, so that the sheet's rim gets an outline too
std::vector<ShapePoint> outlineAtRest(const pita::Pack& pack, const pita::Mesh& mesh) {
    const pita::MeshOutline& shape = mesh.outlines[1];
    if (shape.positions.empty() || shape.faces.empty() || mesh.flags & pita::Mesh::kNoOutline) return {};
    const std::vector<Transform> rest = pose(pack, {}).frames;
    const std::vector<uint8_t> frames = framesOf(shape);
    std::vector<Vec3> places, normals(shape.positions.size());
    for (size_t i = 0; i < shape.positions.size(); i++) places.push_back(rest.at(frames[i])(shape.positions[i]));
    for (const pita::OutlineEdge& face : shape.faces) {
        const Vec3 across = cross(places[face.index[1]] - places[face.index[0]], places[face.index[2]] - places[face.index[0]]);
        const float size = length(across);
        if (!(size > 0)) continue;
        for (size_t i = 0; i < 3; i++) {
            const Vec3& here = places[face.index[i]];
            const Vec3 a = places[face.index[(i + 1) % 3]] - here, b = places[face.index[(i + 2) % 3]] - here;
            const float angle = std::atan2(size, dot(a, b));
            Vec3& normal = normals[face.index[i]];
            if (face.index[3] == 1) normal = normal - (normalized(a) + normalized(b) + across * (1.5f / size)) * angle;
            else normal = normal + across * (angle / size);
        }
    }
    std::vector<ShapePoint> out;
    for (size_t i = 0; i < places.size(); i++) {
        const Vec3 n = normalized(normals[i]);
        const Transform& frame = rest[frames[i]];
        out.push_back({shape.positions[i], {dot(frame.axis[0], n), dot(frame.axis[1], n), dot(frame.axis[2], n)}});
    }
    return out;
}

void Scene::makeOutline(const pita::Pack& pack, const pita::Mesh& mesh, Model& out) {
    const std::vector<ShapePoint> points = outlineAtRest(pack, mesh);
    if (points.empty()) return;
    const pita::MeshOutline& shape = mesh.outlines[1];
    const std::vector<uint8_t> frames = framesOf(shape);
    std::vector<ModelVertex> vertices;
    for (size_t i = 0; i < points.size(); i++) vertices.push_back({points[i].position, packed(points[i].normal), {}, {frames[i], 0, 0, 0}});
    std::vector<uint16_t> indices;
    for (const pita::OutlineEdge& face : shape.faces) indices.insert(indices.end(), face.index.begin(), face.index.begin() + 3);
    out.outlineVertices = gpu::Get().CreateBuffer(vertices.data(), vertices.size() * sizeof(ModelVertex), false);
    out.outlineIndices = gpu::Get().CreateBuffer(indices.data(), indices.size() * sizeof(uint16_t), true);
    out.outlineCount = static_cast<uint32_t>(indices.size());
    out.outlinePlaces = static_cast<uint32_t>(vertices.size());
    if (mesh.flags & pita::Mesh::kOwnOutlineScale) out.outlineScale = mesh.outlineScale;
    if (mesh.flags & pita::Mesh::kOwnOutlineColour)
        for (size_t i = 0; i < 3; i++) out.outlineColour[i] = static_cast<float>(mesh.outlineColour[2 - i]) / 255.0f;
}

// Local light differs even on parts that have the same texture and
// triangles. Match the material once, while making the model. The
// player's pictures and the values for Original stay on the part.
static Vec3 hdOwnLight(pita::Layout layout, std::string_view pack, const pita::TextureLook& skin) {
    const auto grey = [](float value) -> Vec3 { return {value, value, value}; };
    const auto& file = skin.file;
    if (pack == "mxds2dropoff") return grey(0.75f);  // HD 0x238460, by its name: in no file
    if (layout == pita::Layout::HD) return skin.dark;
    if (pack == "cfsp2skydome" && (file.starts_with("sp2starfield") || file.starts_with("nebula"))) return grey(1);
    if (layout == pita::Layout::Xbox) {
        if (pack == "cfds4terrain" || pack == "jhds4landbridge1" || pack == "cfds4rockhill") return {};
        if (pack == "cfds4skydome" && (file == "spdummycolors52551818" || file == "dscliffface01fg39644435" || file == "dssand01fg")) return {};
        if (pack == "cfds1skydome" && (file == "dssand02fg" || file == "dssand02fgroughrd" || file.starts_with("ds1skydomegrnd"))) return grey(0.25f);
        if (pack == "cfsp1terrain" || pack == "cfgenericcheckpointgate" || pack == "rhflagspawnpoint") return grey(0.25f);
        if (pack == "cfsp1kradarsmall") return grey(0.6f);
        if (pack == "dpsp3ramplighton") return grey(2);
        if (pack == "dwsp3bulb") return grey(1);
        if (pack == "jhbulletfx") return grey(0.5f);
        if (file == "explodelight") return grey(0.75f);
        if (pack == "jhsp3flightramp" || (pack == "jhsp1jumpring" && file.empty())) return grey(1.5f);
        if (pack == "dwweaponfactoryjg" && file.empty() && skin.dark == Vec3{}) return grey(0.25f);
    } else {
        if (pack == "dwbigredstar") return {0.5f, 0, 0};
        if (pack == "dwblueswirl") return {0, 0, 0.5f};
        if (pack == "dwpinkstar0") return {2, 2, 0};
        if (pack == "dwspawnpoint") return grey(0.25f);
        if (pack == "dwballoflight") return grey(128.0f / 255.0f);
    }
    return skin.dark;
}

const Scene::Model& Scene::model(const pita::Pack& pack, size_t index) {
    const pita::Mesh& mesh = *pack.meshes.at(index);
    const auto [at, isNew] = models_.try_emplace(&mesh);
    Model& out = at->second;
    if (!isNew || mesh.triangles.empty()) return out;
    // HD Europe 0x1ba730: kind 6 and the panels marked at
    // 0x13d1bc and 0x13d670 share the car pass.
    out.hdCar = (pack.root != pita::kNothing && pita::kindOf(pack) == pita::kCarKind) || pita::function(pack, "jh_DamageNode");
    out.mesh = &mesh;
    out.opacity = mesh.opacity;
    out.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    if (pack.hidesNear) {
        std::vector<std::array<Vec3, 2>> ends(pack.frames.size(), {Vec3{1e9f, 1e9f, 1e9f}, Vec3{-1e9f, -1e9f, -1e9f}});
        for (const pita::Vertex& v : mesh.vertices)
            for (size_t i = 0; i < 3 && v.frame < ends.size(); i++) {
                ends[v.frame][0][i] = std::min(ends[v.frame][0][i], v.position[i]);
                ends[v.frame][1][i] = std::max(ends[v.frame][1][i], v.position[i]);
            }
        for (const auto& [low, high] : ends) out.boxes.push_back({(low + high) * 0.5f, (high - low) * 0.5f});
    }
    std::vector<ModelVertex> vertices;
    vertices.reserve(mesh.vertices.size());
    for (const pita::Vertex& v : mesh.vertices)
        vertices.push_back({v.position,
                            {v.normal[0], v.normal[1], v.normal[2], 0},
                            textureAt(v),
                            {v.frame, 0, 0, 0}});
    std::vector<uint16_t> indices;
    indices.reserve(mesh.triangles.size() * 3);
    for (const pita::Triangle& t : mesh.triangles) indices.insert(indices.end(), t.corner.begin(), t.corner.end());
    const std::string name = lowerText(pack.name);
    for (const pita::MeshPart& part : mesh.parts) {
        Part p;
        p.first = part.triangleBegin * 3;
        p.count = (part.triangleEnd - part.triangleBegin) * 3;
        if (!p.count || part.textures.empty()) continue;
        p.lit = part.flags & 1;
        p.look = pita::textureLook(pack.objects.at(part.textures[0]));
        p.hdOwn = hdOwnLight(pack.layout, name, p.look);
        p.hdLit = p.lit && name != "mxds2dropoff";  // (lit only so that Original shows it: LevelData::readPacks)
        // The ice of the PS2: its light of 2 counts on the ceiling there (0x23b580, unity 128), and its back shows through the front, for the PS2 leaves
        // out no side of a mesh (0x23bfb0: only the outlines have bit 0x800). HD has no ceiling, and other ice
        if (pack.layout == pita::Layout::Overdrive && name == "dpicecube") p.hdMost = 168.0f / 128.0f, p.bothSides = true;
        // Two of HD's files name signal 25, but the game puts 1 there, and they shine steadily, not only on the beat:
        // the ice when the freeze ray makes it (0x622f8), the red ball when its pack is read (0x238460)
        if (pack.layout == pita::Layout::HD && (name == "dpicecube" || name == "mxsplineboxsphere3seg")) p.look.brightness = 0x3f800000;
        if (pack.layout == pita::Layout::Xbox) {
            // Sky materials with bit 0 cleared on both later discs.
            // The castle's two flat tints are the moon and the clouds.
            if (name == "cfsp2skydome" ||
                (name == "cftr3skydome" && p.look.file.empty()) ||
                (name == "cfds1skydome" && p.look.file == "dssand02fgroughrd2"))
                p.hdLit = false;
        }
        p.ramp = ramp_;
        const auto signs = part.textures.size() > 2 && data_ ? laterSigns(*data_, pack) : SignSheet{};
        if (weaponSigns(pack) == &part) p.hdOwn = {1, 1, 1};  // HD 0x37b544: whatever its pictures say
        const auto& source = signs.part ? *signs.pack : pack;
        for (const uint32_t one : signs.part ? signs.part->textures : part.textures) {
            const std::string file = pita::textureLook(source.objects.at(one)).file;
            if (file.empty() || (part.textures.size() == 2 && !p.pictures.empty())) break;
            const gpu::Handle picture = texture(file);
            if (!picture && p.pictures.empty()) break;
            p.pictures.push_back(picture ? picture : white_);
        }
        if (part.textures.size() == 2) {
            const pita::TextureLook second = pita::textureLook(pack.objects.at(part.textures[1]));
            if (second.isRamp() && !second.file.empty())
                if (const gpu::Handle own = texture(second.file)) p.ramp = own, p.across = !second.followsLight();
            if (!second.isRamp() && !second.file.empty()) p.other = texture(second.file), p.otherSampler = samplerOf(second).Key(), p.otherLook = second;
        }
        p.whole = p.pictures.size() == 1 && whole_.contains(p.pictures.front());
        p.sampler = samplerOf(p.look).Key();
        out.parts.push_back(std::move(p));
    }
    out.vertices = gpu::Get().CreateBuffer(vertices.data(), vertices.size() * sizeof(ModelVertex), false);
    out.indices = gpu::Get().CreateBuffer(indices.data(), indices.size() * sizeof(uint16_t), true);
    makeOutline(pack, mesh, out);
    makeShadow(pack, mesh, out);
    return out;
}

ViewBlock viewOf(const Camera& camera, const Scene::Look& look, float aspect) {
    const Vec3 light = normalized(look.light), eye = camera.place.position;
    ViewBlock view{};
    view.rows = camera.rows(aspect);
    view.eye = {eye[0], eye[1], eye[2], 1};
    view.light = {light[0], light[1], light[2], 0};
    view.outline = {kOutlineUnit, kOutlineUnit, static_cast<float>(look.samples), look.pixel};  // the normal comes with the view's scale
    return view;
}

Posed::Burn burnOf(const world::SeenBurn& seen, const Transform& root) {
    const Vec3 n = seen.normal, side = seen.ash ? n * -1.0f : n;
    return {root(seen.middle), root.turn(side), root.turn({n[1] + n[2], n[2] + n[0], n[0] + n[1]}), seen.ash ? seen.way + 0.5f : 0.5f - seen.way, seen.texture, seen.ash};
}

gpu::Draw Scene::partOf(const Posed& thing, const Part& part, const Look& look, float fading) {
    using Blend = pita::TextureLook::Blend;
    gpu::Sampler clamp;
    clamp.u = clamp.v = gpu::Address::Clamp;
    clamp.mip = gpu::Filter::None;
    gpu::Draw draw;
    draw.layout = layout_;
    draw.state.cull = part.bothSides ? gpu::Cull::None : gpu::Cull::Clockwise;
    draw.state.depthFunc = gpu::Compare::Less;
    draw.first = part.first, draw.count = part.count;
    const bool second = part.other && look.drawing != Drawing::Cartoon, picture = second || !part.pictures.empty();
    const pita::TextureLook& skin = second ? part.otherLook : part.look;
    const bool lit = look.hdLighting ? part.hdLit : part.lit;
    const Vec3& local = look.hdLighting && !second ? part.hdOwn : skin.dark;
    const bool plastic = look.drawing == Drawing::Plastic;
    auto ramp = part.ramp;
    if (ramp == ramp_) {
        if (look.hdLighting && hdRamp_) ramp = plastic ? hdPlasticRamp_ : hdRamp_;
        else if (plastic) ramp = plasticRamp_;
    }
    draw.texture = {ramp, second ? part.other : picture ? part.pictures[thing.picture % part.pictures.size()] : white_};
    if (thing.hudTexture && picture && !second) draw.texture[1] = thing.hudTexture;
    if (part.across) clamp.mip = gpu::Filter::Point;
    draw.sampler[0] = clamp.Key(), draw.sampler[1] = second ? part.otherSampler : part.sampler;

    const Blend blend = skin.blend();
    const float strength = valueOf(skin.brightness, thing, look);
    LookBlock block{};
    const bool ps2 = !look.hdLighting && thing.pack->layout == pita::Layout::Overdrive && !plastic;
    const float signal = pita::signalNumber(skin.brightness) ? strength : 1.0f;
    if (look.hdLighting) block.shine[3] = 1;
    if (ps2) block.shine[2] = picture ? 128.0f : 255.0f;
    for (size_t i = 0; i < 3; i++) {
        const float own = look.surroundings[i] + local[i];
        if (look.hdLighting) block.colour[i] = std::min(hdLight(own, strength, lit, look.film ? kHDFilmContrast : kHDContrast), part.hdMost);
        else if (ps2) block.colour[i] = overdriveLight(own, signal, lit, picture);
        else block.colour[i] = std::clamp(lit ? own * strength * kOwnLight : (own - kUnlitLess) * strength, 0.0f, 1.0f);
        if (!picture) block.plain[i] = skin.light[i];
    }
    block.plain[3] = part.across;
    if (thing.ball && thing.ball->flame) {  // (0x5f4c0: dark, white, and this ramp)
        if (const gpu::Handle flameRamp = texture(pita::textureLook(*thing.ball->flame).file)) draw.texture[0] = flameRamp;
        for (size_t i = 0; i < 3; i++) block.colour[i] = look.hdLighting ? 1.0f : 0.0f, block.plain[i] = 1;
    }
    if (!ps2 && lit && !picture) block.colour[0] = block.colour[1] = block.colour[2] = (block.colour[0] + block.colour[1] + block.colour[2]) / 3;
    // What is solid leaves in the picture's alpha how much a shadow takes from it (0x1223a0)
    block.colour[3] = blend == Blend::None ? (ps2 || !lit ? kShadowDepth : part.across ? 1.0f : kRampShadowDepth) : blend == Blend::Add && !skin.hasOwnAlpha() ? 0.0f : valueOf(skin.cover, thing, look);
    if (plastic && blend == Blend::None && !(lit && part.across)) block.colour[3] *= kPlasticShadow;
    if (plastic && lit && picture) block.shine[pita::kindOf(*thing.pack) == 1 ? 1 : 0] = 1;  // 0x1251b0
    // Lit and without a picture its own light stands where the cover goes, and counts twice (0x123e00, 0x1251b0): next to nothing is seen of it
    if (!look.hdLighting && !ps2 && lit && !picture && blend != Blend::None) block.colour[3] = block.colour[0] * block.colour[0];
    block.mode = {lit ? 1.0f : 0.0f, picture ? 1.0f : 0.0f, blend == Blend::None ? 0.0f : 1.0f, fading};
    draw.uniform[2] = gpu::Get().Uniform(&block, sizeof block);

    if (blend != Blend::None) {
        draw.state.blend = 1;
        draw.state.writeMask = 7;
        draw.state.source = blend == Blend::Add ? gpu::Factor::One : gpu::Factor::SrcAlpha;
        draw.state.destination = gpu::Factor::InvSrcAlpha;
        draw.state.depthWrite = blend == Blend::CutOut;
        draw.alphaReference = blend == Blend::Mix ? kMixReference : blend == Blend::CutOut ? kCutOutReference : 0;
        if (ps2) draw.state.cull = gpu::Cull::None;  // (the PS2 leaves out no backs; those of solid parts hardly show)
    }
    if (skin.onlyBehind()) {
        draw.state.depthFunc = gpu::Compare::Greater;
        draw.state.depthWrite = 0;
        draw.state.cull = gpu::Cull::None;
    }
    return draw;
}

// 0x116570: what light falls on by one program (0x1257f0), all else by another (0x125fe0). Fire and ramps are left out
gpu::Draw Scene::pencilPartOf(const Posed& thing, const Part& part, const Look& look, float fading) {
    using Blend = pita::TextureLook::Blend;
    gpu::Draw draw = partOf(thing, part, look, fading);
    const pita::TextureLook& skin = part.other ? part.otherLook : part.look;
    const Blend blend = skin.blend();
    const bool picture = part.other || !part.pictures.empty(), added = blend == Blend::Add;
    gpu::Sampler sharper = gpu::Sampler::FromKey(draw.sampler[1]);
    sharper.mip = gpu::Filter::Linear, sharper.lodBias = kPencilSharper;
    draw.sampler[1] = sharper.Key();
    draw.texture[4] = directions_, draw.sampler[4] = gpu::Sampler{gpu::Address::Clamp, gpu::Address::Clamp, gpu::Address::Clamp}.Key();
    LookBlock block{};
    block.mode = {part.lit ? 1.0f : 0.0f, picture ? 1.0f : 0.0f, blend == Blend::None ? 0.0f : 1.0f, fading};
    const PencilGrey grey = pencilGrey(added);
    block.pencil = {static_cast<float>(part.lit ? InLight : !picture ? Plain : blend == Blend::None ? Strokes : Grey), grey.gain, grey.lift, 0};
    if (!part.lit && !picture) {
        float all = 0;
        for (size_t i = 0; i < 3; i++) {
            float c = std::min(look.surroundings[i] + skin.dark[i], 1.0f) * skin.light[i];
            if (added) c = std::clamp(c, 0.0f, kPencilWeak);
            else if (blend != Blend::None) c = std::clamp(c, kPencilWeak, kPencilStrong);
            all += c * kPencilTakes[i];
        }
        block.colour.fill(all);
    }
    draw.uniform[2] = gpu::Get().Uniform(&block, sizeof block);
    if (!part.lit) pencilBlend(draw.state, added);
    return draw;
}

// 0x123310: a part with a second picture, given to all parts by 0x11bb10. Its own picture and the second, twice as bright; no light falls on it
gpu::Draw Scene::burningPartOf(const Posed& thing, const Part& part, const Look& look, float fading) {
    gpu::Draw draw = partOf(thing, part, look, fading);
    const gpu::Handle own = part.pictures.empty() ? white_ : draw.texture[1];
    const pita::TextureLook fire = pita::textureLook(*thing.burn->texture);
    const gpu::Handle picture = texture(fire.file);
    draw.texture = {own, picture ? picture : white_};
    draw.sampler[0] = part.sampler, draw.sampler[1] = samplerOf(fire).Key();
    LookBlock block{};
    for (size_t i = 0; i < 3; i++) block.colour[i] = part.pictures.empty() ? part.look.light[i] : 1.0f;
    block.mode = {thing.burn->ash ? 3.0f : 2.0f, 1, 0, fading};
    draw.uniform[2] = gpu::Get().Uniform(&block, sizeof block);
    return draw;
}

gpu::Draw Scene::outlineOf(const Posed& thing, const Model& model, const Look& look, float width, float fading, float inWorld) const {
    constexpr float kOfCar = 0x11 / 255.0f, kOfOthers = 0x77 / 255.0f;  // g_dxCarSketchSiloColor 0x2a2978, g_dxDefaultSketchSiloColor 0x2a2974
    const float grey = thing.ofCar || pita::kindOf(*thing.pack) == pita::kCarKind ? kOfCar : kOfOthers;
    OutlineBlock block{look.drawing == Drawing::Pencil ? Row{grey, grey, grey, 1} : model.outlineColour, {width * model.outlineScale, fading, inWorld, 0}};
    gpu::Draw draw;
    draw.layout = layout_;
    draw.state.depthFunc = gpu::Compare::Less;
    draw.state.cull = gpu::Cull::CounterClockwise;
    draw.uniform[2] = gpu::Get().Uniform(&block, sizeof block);
    draw.indices = model.outlineIndices;
    draw.count = model.outlineCount;
    return draw;
}

namespace {

// The vertices of this picture alone; `at` where they begin among the frame's own
template <class Rest>
uint32_t stream(const std::vector<ShapePoint>& points, Rest rest) {
    uint32_t at = 0;
    std::vector<ModelVertex> vertices;
    vertices.reserve(points.size());
    for (size_t i = 0; i < points.size(); i++) vertices.push_back(rest(i, ModelVertex{points[i].position, packed(points[i].normal), {}, {}}));
    const size_t bytes = vertices.size() * sizeof(ModelVertex);
    std::memcpy(gpu::Get().Vertices(bytes, sizeof(ModelVertex), at), vertices.data(), bytes);
    return at;
}

}  // namespace

void Scene::draw(std::span<const Shaped> things, const Camera& camera, const Look& look, int width, int height) {
    using Blend = pita::TextureLook::Blend;
    gpu::Device& device = gpu::Get();
    const ViewBlock view = viewOf(camera, look, static_cast<float>(width) / static_cast<float>(height));
    const uint32_t viewAt = gpu::Get().Uniform(&view, sizeof view);
    constexpr FilmBlock kNoFilm{};
    const uint32_t noFilm = device.Uniform(&kNoFilm, sizeof kNoFilm);
    struct Seen {
        const Shaped* shaped;
        const Model* model;
        uint32_t bones, mesh, outline;
        float fading;
    };
    std::vector<Seen> seen;
    for (const Shaped& s : things) {
        const pita::Pack& pack = *s.thing.pack;
        if (!pack.mesh || s.thing.frames.size() > kMostFrames) continue;
        const Model& m = model(pack, 0);
        if (m.parts.empty()) continue;
        Seen one{&s, &m, framesFor(s.thing), 0, 0, std::clamp(std::trunc((1.0f - valueOf(m.opacity, s.thing, look)) * 7.5f), 0.0f, 7.0f)};
        const auto& own = pack.mesh->vertices;
        if (!s.mesh.empty())
            one.mesh = stream(s.mesh, [&](size_t i, ModelVertex v) {
                v.uv = s.uv.empty() ? textureAt(own.at(i)) : s.uv.at(i), v.bone[0] = own.at(i).frame;
                return v;
            });
        if (!s.outline.empty() && m.outlineCount) {
            const std::vector<uint8_t> frames = framesOf(pack.mesh->outlines[1]);
            one.outline = stream(s.outline, [&](size_t i, ModelVertex v) {
                v.bone[0] = frames.at(i);
                return v;
            });
        }
        seen.push_back(one);
    }
    const auto finish = [&](gpu::Draw& draw, const Seen& s, gpu::Handle still, bool moves, uint32_t at) {
        draw.vertices[0] = moves ? gpu::kStream : still, draw.vertexOffset[0] = moves ? at : 0;
        draw.uniform[0] = viewAt, draw.uniform[1] = noFilm, draw.uniform[3] = s.bones;
        device.Add(draw);
    };
    const auto parts = [&](bool last) {
        for (const Seen& s : seen)
            for (const Part& part : s.model->parts) {
                if ((part.look.blend() == Blend::Mix || part.look.blend() == Blend::Add) != last) continue;  // 0x274e08
                gpu::Draw draw = look.drawing == Drawing::Pencil ? pencilPartOf(s.shaped->thing, part, look, s.fading) : partOf(s.shaped->thing, part, look, s.fading);
                draw.program = mesh_.of(false, s.fading > 0 || draw.alphaReference), draw.indices = s.model->indices;
                finish(draw, s, s.model->vertices, !s.shaped->mesh.empty(), s.mesh);
            }
    };
    parts(false);
    for (const Seen& s : seen) {
        if (!look.outlines || !s.model->outlineCount) continue;
        gpu::Draw draw = outlineOf(s.shaped->thing, *s.model, look, kWidestOutline, s.fading, kOutlineUnit / (2 * camera.focal));
        draw.program = outline_.of(false, s.fading > 0);
        finish(draw, s, s.model->outlineVertices, !s.shaped->outline.empty(), s.outline);
    }
    parts(true);
}

void Scene::draw(std::span<const Posed> things, std::span<const Posed> more, const Camera& camera, const Look& look, int width, int height, const Others& others, FrameRows shared) {
    gpu::Device& device = gpu::Get();
    const Vec3 light = normalized(look.light), eye = camera.place.position;
    const ViewBlock view = viewOf(camera, look, static_cast<float>(width) / static_cast<float>(height));
    const uint32_t viewAt = gpu::Get().Uniform(&view, sizeof view);
    gpu::Moving moving;
    moving.key = uint64_t{camera.jumps & 0xffffffu} << 8 | (camera.view + 1u), moving.kind = gpu::Moving::View, moving.main = true;
    moving.at = viewAt, moving.bytes = sizeof(ViewBlock::rows) + sizeof(ViewBlock::eye);
    device.Follow(moving);

    struct Seen {
        const Posed* thing;
        const Posed::Burn* burn;
        const Model* model;
        const Model* next;  // of a film
        uint32_t bones, times;
        Row film;
        float fading;  // steps, of 8
        float distance;
        bool car;
        bool direct;
        bool outlined;
    };
    std::vector<Seen> seen, unseen, looseSolid, looseMixed, looseAdded;
    using Blend = pita::TextureLook::Blend;
    std::deque<Posed> facing;
    std::optional<uint32_t> noFilm;
    const Vec3& ahead = camera.place.axis[2];
    const auto projectedHalf = [](const Vec3& half, const Vec3& direction) {
        return std::abs(half[0] * direction[0]) + std::abs(half[1] * direction[1]) + std::abs(half[2] * direction[2]);
    };
    // 0x3e2430 projects in the root's axes, even while the mesh bends.
    const auto depths = [&](const Posed& item, const RootBox& box) {
        const auto& root = item.frames.front();
        const Vec3 local{dot(ahead, root.axis[0]), dot(ahead, root.axis[1]), dot(ahead, root.axis[2])};
        const float middle = dot(box.centre, local);
        const float reach = projectedHalf(box.half, local);
        const float origin = dot(root.position - eye, ahead);
        return std::pair{origin + (middle - reach), origin + (middle + reach)};
    };
    for (size_t n = 0; n < things.size() + more.size(); n++) {
        const Posed& any = n < things.size() ? things[n] : more[n - things.size()];
        if (!any.pack || !any.pack->mesh || any.frames.empty() || any.frames.size() > kMostFrames) continue;
        if (any.ball && any.ball->hdLighting && *any.ball->hdLighting != look.hdLighting) continue;
        if (any.cloakedFor && look.watched && any.cloakedFor != look.watched) continue;
        const Posed& thing = any.facing ? facing.emplace_back(facingEye(any, camera)) : any;
        const pita::Pack::Distances& limits = thing.pack->distances;
        float distance;
        bool behind;  // its shadow may still be seen
        const bool panel = look.hdLighting && thing.ball && thing.ball->panelCar;
        const bool loose = look.hdLighting && thing.ball && thing.ball->temporary;
        const bool direct = thing.ball && !panel && !loose;
        bool outlined = !thing.ball || thing.ball->outlined;
        if (look.hdLighting && !direct && !thing.pack->frames.empty()) {
            const auto& box = rootBox(*thing.pack);
            const Vec3 delta = thing.frames.front().position - eye;
            if (loose) {
                // Temporary list (0x1ac010, 0x1ac334): the centre gates
                // submission. The outline itself still uses the local box.
                const float depth = dot(delta, ahead), end = thing.ball->end;
                if (depth < 1 || depth >= end) continue;
                outlined = depth < std::min(end * kHDOutlineEnd, 75.0f);
            } else {
                if (panel) {
                    // 0x13e72c checks the car before submitting its replacement panel.
                    const auto owner = std::ranges::find(things, thing.ball->panelCar, &Posed::number);
                    if (owner == things.end() || !owner->pack || owner->pack->frames.empty() || owner->frames.empty()) continue;
                    if (depths(*owner, rootBox(*owner->pack)).first >= limits.end) continue;
                }
                const float range = limits.end + box.extent;
                if (dot(delta, delta) >= range * range) continue;  // HD 0x1bdb14
            }
            const auto [front, back] = depths(thing, box);
            distance = front;
            behind = !loose && back < camera.nearest;
        } else {
            const float middle = dot(thing.middle - eye, ahead);
            const float reach = projectedHalf(thing.half, ahead);
            distance = middle - reach;
            if (distance >= (thing.ball ? thing.ball->end : limits.end)) continue;
            behind = middle + reach < camera.nearest;
        }
        if (direct && ((behind && !thing.ball->scattered) || length(thing.frames[0].position - eye) < thing.ball->nearest)) continue;
        size_t mesh = 0;
        const size_t last = thing.pack->meshes.size() - 1;
        std::optional<size_t> next;
        Row film{};
        if (thing.pack->film && last > 0) {
            const float time = thing.signals.at(thing.pack->film - 1u);
            const auto [from, to] = thing.pack->filmPictures(time);
            mesh = from, next = to;
            film = {time, thing.pack->meshes[from]->filmTime, thing.pack->meshes[to]->filmTime, 0};
            // 0x5f2c0: behind its last picture a flame goes back to its first one
            if (const float end = thing.pack->meshes[last]->filmTime; thing.ball && time > end) mesh = last, next = 0, film = {time, end, end + kFlameGoes, 0};
        } else if (last > 0 && distance > limits.finest && !direct && !loose) {
            const float steps = distance < limits.coarsest ? (distance - limits.finest) * limits.coarser : static_cast<float>(kCoarsest);
            mesh = std::min(static_cast<size_t>(std::lround(steps)), last);
        }
        const Model& m = model(*thing.pack, mesh);
        if (m.parts.empty()) continue;
        if (cameraIn(m.boxes, thing, camera)) continue;
        const Model* other = next ? &model(*thing.pack, *next) : nullptr;
        if (other && other->vertexCount != m.vertexCount) other = nullptr;
        const float opacity = valueOf(m.opacity, thing, look) * thing.cloak;
        if (!other) film = {};
        const float fading = std::clamp(std::trunc((1.0f - opacity) * 7.5f), 0.0f, 7.0f);  // 0x122b10
        FilmBlock block{film};
        const Posed::Burn* burn = thing.burn && look.drawing != Drawing::Pencil ? &*thing.burn : nullptr;  // 0x905e0, 0x912d0
        if (burn) {
            const Vec3 &at = burn->middle, &across = burn->plane, &a = burn->along;
            block.middle = {at[0], at[1], at[2], 1}, block.plane = {across[0], across[1], across[2], burn->offset}, block.along = {a[0], a[1], a[2], 0};
        }
        // Only burning things and films have their own values to interpolate.
        const bool plain = !burn && !other;
        const uint32_t times = plain && noFilm ? *noFilm : device.Uniform(&block, sizeof block);
        if (plain) noFilm = times;

        // The camera picks the mesh and the parts to draw. The transforms,
        // bends and their interpolation are common to all eyes in this frame.
        uint32_t bones;
        if (n < shared.size() && n < things.size() && !any.facing) {
            auto& rows = shared[n];
            if (!rows) rows = framesFor(thing);
            bones = *rows;
        } else bones = framesFor(thing);
        const bool car = look.hdLighting && m.hdCar;
        auto* list = behind ? &unseen : &seen;
        if (loose) {
            // 0x1ba82c requests neither shadow bit. All parts of a loose
            // piece go together, with additive taking priority over mixed.
            list = &looseSolid;
            for (const Part& part : m.parts) {
                if (part.look.blend() == Blend::Add) {
                    list = &looseAdded;
                    break;
                }
                if (part.look.blend() != Blend::None) list = &looseMixed;
            }
        }
        list->push_back({&thing, burn, &m, other, bones, times, film, fading, distance, car, direct, outlined});
        if (thing.identity && burn) {
            moving = {};
            moving.key = uint64_t{thing.identity} << 32 | uint64_t{(thing.jumps << 1 | uint32_t{burn->ash}) & 0xffffffu} << 8 | kBurnKey;
            moving.at = times + offsetof(FilmBlock, middle), moving.bytes = sizeof block - offsetof(FilmBlock, middle);
            device.Follow(moving);
        }
        if (!thing.identity || !other) continue;
        moving = {};
        moving.key = uint64_t{thing.identity} << 32 | uint64_t{thing.jumps & 0xffffffu} << 8 | kFilmKey;
        moving.at = times, moving.bytes = sizeof(float), moving.limit = kFilmLeap;
        device.Follow(moving);
    }

    // 0x5f6f0: fire is lit from the eye, level, by a light of its own
    std::vector<std::pair<Vec3, uint32_t>> flames;
    const auto flameView = [&](const Vec3& at) {
        const auto known = std::ranges::find(flames, at, &std::pair<Vec3, uint32_t>::first);
        if (known != flames.end()) return known->second;
        ViewBlock own = view;
        const Vec3 way = at - eye;
        const float size = std::hypot(way[0], way[1]);
        own.light = {size > 0 ? way[0] / size : 0, size > 0 ? way[1] / size : 0, size > 0 ? 0.0f : 1.0f, 0};
        const uint32_t block = device.Uniform(&own, sizeof own);
        gpu::Moving turning = {};
        turning.key = uint64_t{camera.jumps & 0xffffffu} << 8 | (camera.view + 1u) | uint64_t{flames.size() + 1} << 40;
        turning.kind = gpu::Moving::View, turning.at = block, turning.bytes = sizeof own.rows + sizeof own.eye;
        device.Follow(turning);
        flames.push_back({at, block});
        return block;
    };

    const auto add = [&](const Seen& s, const Part& part) {
        gpu::Draw draw = look.drawing == Drawing::Pencil ? pencilPartOf(*s.thing, part, look, s.fading) : s.burn && s.burn->texture ? burningPartOf(*s.thing, part, look, s.fading) : partOf(*s.thing, part, look, s.fading);
        draw.program = mesh_.of(!s.thing->bends.empty(), s.fading > 0 || draw.alphaReference || (s.burn && s.burn->ash));
        draw.vertices[0] = s.model->vertices;
        if (s.next) draw.vertices[1] = s.next->vertices, draw.layout = filmLayout_;
        draw.indices = s.model->indices;
        draw.uniform[0] = s.thing->ball && s.thing->ball->flame ? flameView(s.thing->ball->middle) : viewAt;
        draw.uniform[1] = s.times, draw.uniform[3] = s.bones;
        device.Add(draw);
    };

    // Ours: the original shows the black inside of a thing that the eye is in, a cloud of smoke, a part of a car that flies by, a rock. This frame's pictures lie
    // between the step before and this one, so a thing also counts when the eye was in it then
    std::vector<uint32_t>& around = around_[camera.view];
    std::vector<uint32_t> nowAround;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float nearly = camera.nearest * (1 + (aspect + 1) / camera.upwards());  // at least as far as the corners of the picture's near side
    within_ = 0;
    const auto within = [&](const Seen& s) {
        const Posed& thing = *s.thing;
        const uint32_t name = thing.number ? thing.number : thing.identity;  // the ground has no identity, a puff no number
        const bool before = name && std::ranges::find(around, name) != around.end();
        if (!thing.ball) {
            const Vec3 way = eye - thing.middle;
            for (size_t k = 0; k < 3; k++)
                if (std::abs(way[k]) > thing.half[k] + nearly) return before;
        }
        if (!s.model->inside) s.model->inside = std::make_unique<const Inside>(*s.model->mesh);
        if (!s.model->inside->holds(thing, camera, aspect)) return before;
        nowAround.push_back(name);
        return true;
    };

    // 0x132560: after all that is mixed; but what a function draws itself (0x4edb0, 0x5a570) has its outline with it, and light then lies over that
    const auto outlines = [&](const std::vector<Seen>& list, bool ofBalls) {
        for (const Seen& s : list) {
            if (!look.outlines) break;
            if (ofBalls != s.direct || !s.outlined || (s.burn && s.burn->ash)) continue;  // (0x905e0)
            const auto& ball = s.thing->ball;
            const float range = ball && ball->outlineRange > 0 ? ball->outlineRange : s.thing->pack->distances.end;
            const float end = range * (look.hdLighting && !ofBalls ? kHDOutlineEnd : kOutlineEnd);
            // 0x1178c0 also stops at the mesh's limit for a direct draw. A damaged panel
            // can stay visible as long as its car, far past the end of the width ramp.
            if (!s.model->outlineCount || s.distance >= end) continue;
            if (s.direct && s.thing->ball->outlinedWithin > 0 && s.distance >= s.thing->ball->outlinedWithin) continue;
            if (within(s)) {
                within_++;
                continue;
            }
            float wide = kWidestOutline;
            if (s.distance > kOutlineFrom) wide -= (s.distance - kOutlineFrom) / (end - kOutlineFrom) * kOutlineLoss;
            gpu::Draw draw = outlineOf(*s.thing, *s.model, look, wide, s.fading, 0);
            draw.program = outline_.of(!s.thing->bends.empty(), s.fading > 0);
            draw.vertices[0] = s.model->outlineVertices;
            if (s.next && s.next->outlinePlaces == s.model->outlinePlaces) draw.vertices[1] = s.next->outlineVertices, draw.layout = filmLayout_;
            draw.uniform[0] = viewAt, draw.uniform[1] = s.times, draw.uniform[3] = s.bones;
            device.Add(draw);
        }
    };

    // Each shadow counts in the stencil how often its space begins before the picture, less how often it ends there. With the
    // camera in it that goes wrong: then it counts what lies behind the picture, and needs lids. Those lie on the thing
    // itself and count always; in the files they face into the space, so they count like the walls before the picture (0x1169f0)
    const auto cast = [&](const Seen& s) {
        if (look.hdLighting ? !s.car : s.direct) return;
        if (!s.model->shadow || s.thing->cloakedFor || (s.burn && s.burn->ash)) return;
        if (s.distance >= s.thing->pack->distances.end * (look.hdLighting ? kHDShadowEnd : kOutlineEnd)) return;
        const Vec3 end = s.thing->shadowFrom + light * s.model->shadowLength;
        ShadowBlock block{{end[0], end[1], end[2], 1}, s.film};
        block.times[3] = s.fading;
        gpu::Draw draw;
        draw.program = shadow_.of(!s.thing->bends.empty(), s.fading > 0), draw.layout = shadowLayout_;
        draw.uniform[0] = viewAt;
        draw.state.depthFunc = gpu::Compare::Less;
        draw.vertices[0] = s.model->shadow;
        if (s.next && s.next->walls == s.model->walls && s.next->lids == s.model->lids) draw.vertices[1] = s.next->shadow, draw.layout = shadowFilmLayout_;
        else block.times[2] = 0;
        draw.uniform[1] = device.Uniform(&block, sizeof block);
        draw.uniform[3] = s.bones;
        if (s.thing->identity) {
            moving = {};
            moving.key = uint64_t{s.thing->identity} << 32 | uint64_t{s.thing->jumps & 0xffffffu} << 8 | kEndKey;
            moving.at = draw.uniform[1], moving.bytes = sizeof block.end;
            device.Follow(moving);
            if (s.next) {
                moving.key ^= kEndKey ^ kFilmKey ^ uint64_t{1} << 31;
                moving.at += offsetof(ShadowBlock, times), moving.bytes = sizeof(float), moving.limit = kFilmLeap;
                device.Follow(moving);
            }
        }
        draw.state.writeMask = 0;
        draw.state.depthWrite = 0;
        draw.state.cull = gpu::Cull::Count;
        draw.state.stencil = 1;
        draw.count = s.model->walls;
        if (!inShadow(*s.thing, end, camera)) {
            draw.state.stencilPass = gpu::StencilOp::IncrementWrap;
            device.Add(draw);
            return;
        }
        draw.state.stencilDepthFail = gpu::StencilOp::DecrementWrap;
        device.Add(draw);
        draw.first = s.model->walls, draw.count = s.model->lids;
        draw.state.depthFunc = gpu::Compare::Always;
        draw.state.stencilDepthFail = gpu::StencilOp::Keep, draw.state.stencilPass = gpu::StencilOp::IncrementWrap;
        device.Add(draw);
    };
    const auto shadows = [&] {
        for (const Seen& s : seen) cast(s);
        for (const Seen& s : unseen) cast(s);
        // Then what lies in any of them gets darker, by its own alpha (0x110bb0)
        constexpr float kWhole[] = {-1, -1, 3, -1, -1, 3};
        gpu::Draw draw;
        uint32_t offset = 0;
        std::memcpy(device.Vertices(sizeof kWhole, 8, offset), kWhole, sizeof kWhole);
        constexpr ShadowBlock kNothing{};
        draw.uniform[0] = viewAt, draw.uniform[1] = device.Uniform(&kNothing, sizeof kNothing);
        draw.program = darken_, draw.layout = darkenLayout_;
        draw.vertices[0] = gpu::kStream, draw.vertexOffset[0] = offset;
        draw.count = 3;
        draw.state.depthTest = draw.state.depthWrite = 0;
        draw.state.cull = gpu::Cull::None;
        draw.state.writeMask = 7;
        draw.state.blend = 1;
        draw.state.source = gpu::Factor::Zero, draw.state.destination = gpu::Factor::InvDstAlpha;
        if (look.drawing == Drawing::Pencil) draw.state.destination = gpu::Factor::InvConstantAlpha, draw.blendColour = static_cast<uint32_t>(std::lround(kShadowDepth * 255)) << 24;  // everywhere as much
        draw.state.stencil = 1;
        draw.state.stencilFunc = gpu::Compare::NotEqual;
        device.Add(draw);
    };

    // Cutouts go with solid parts on Xbox (0x27f804), with glass
    // in HD (0x1ba960 and the table at 0x4b92d8). The nebula in the
    // PS2's sky is a cutout without a hole, and lies behind the glass.
    const auto pass = [&](Blend blend, bool car) {
        for (const Seen& s : seen) {
            if (s.car != car) continue;
            for (const Part& part : s.model->parts) {
                Blend group = part.look.blend();
                if (group == Blend::CutOut) group = look.hdLighting && !part.whole ? Blend::Mix : Blend::None;
                if (group == blend) add(s, part);
            }
        }
    };
    // 0x1aeda8, 0x1aedd8, 0x1af0dc. Each list has the newest first.
    const auto pieces = [&](const std::vector<Seen>& list) {
        for (auto it = list.rbegin(); it != list.rend(); ++it)
            for (const Part& part : it->model->parts) add(*it, part);
    };
    pass(Blend::None, false);
    if (look.hdLighting) {
        // 0x1aed68–0x1aed84: only pass 9 casts, between solid scenery
        // and solid cars. The world shadow bit (4) has no draw call.
        if (look.shadows) shadows();
        pass(Blend::None, true);
        pieces(looseSolid);
    }
    outlines(seen, true);
    if (others.solid) others.solid(viewAt);
    // HD 0x1ba898 scans in submission order, scenery then cars.
    if (!look.hdLighting) std::stable_sort(seen.begin(), seen.end(), [](const Seen& a, const Seen& b) { return a.distance > b.distance; });
    for (const Blend blend : {Blend::Mix, Blend::Add}) {
        pass(blend, false);
        if (look.hdLighting) {
            pass(blend, true);
            pieces(blend == Blend::Mix ? looseMixed : looseAdded);
        }
        const auto& other = blend == Blend::Mix ? others.mixed : others.added;
        if (other) other(viewAt);
    }

    outlines(looseSolid, false);  // 0x1ae818
    outlines(seen, false);

    around = std::move(nowAround);

    if (!look.hdLighting && look.shadows) shadows();
    if (others.last) others.last(viewAt);
}

}  // namespace rerun::view
