#pragma once
// Draws packs and levels as the files describe them: every frame at its rest place, one light, outlines. The passes of
// the original (shadows, glows, moving textures) come with the game's own renderer.
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "data/disc.h"
#include "render/gpu.h"
#include "view/bend.h"
#include "view/camera.h"
#include "view/drawing.h"
#include "view/inside.h"
#include "world/picture.h"

namespace rerun::view {

// A frame that bends: what is at p in it is at bentPlace(now, p) in the world, and was at bentPlace(before, p) one step ago
struct Bent {
    size_t frame = 0;
    Bend now, before;
    std::array<Vec3, 3> axes = Transform{}.axis, axesBefore = axes;  // of the frame: what bends turns with it between two steps
};

// A pack at its place, with a transform for each of its frames
struct Posed {
    const pita::Pack* pack = nullptr;
    std::vector<Transform> frames;
    std::vector<Transform> before;  // where they were one step ago, as the world has it. Empty: where they are
    std::vector<uint8_t> axles;     // SeenFrame::axle of each; none if none is a wheel
    std::vector<Bent> bends;  // of its frames; their transforms only turn the normals
    Vec3 middle{}, half{};  // of the box around it, in the world
    Vec3 shadowFrom{};      // the root's place of what it hangs on: its shadow comes to a point behind that
    // For pictures between two steps: the same number in each step for the same thing, 0 for what never moves. `jumps` goes up
    // when it was put somewhere else, so that it does not slide there
    uint32_t identity = 0;
    uint32_t number = 0;   // of its pack in the world, also when that never moves
    uint32_t jumps = 0;
    std::array<float, 11> signals{0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};  // 1 to 11 of the instance: 1 to 4 also move films, 5 is its life
    uint32_t cloakedFor = 0;  // identity of a car: only the view that follows it shows this
    float cloak = 1;          // and so much of it
    bool ofCar = false;    // or of what hangs on one (0x115990): Pencil draws it darker
    gpu::Handle hudTexture = 0;  // the HUD pointer has one textured part. Borrowed from Flat for this draw
    uint32_t picture = 0;  // which one of a part with a series of textures: the weapon on a billboard
    // A function's own drawing (world::SeenBall). Its box is that of
    // the function's pack, or only a point for an independent effect.
    struct Ball {
        std::optional<float> fifteen;  // signal 15 of the world for it
        const pita::Object* flame = nullptr;
        Vec3 middle{};
        bool outlined = false;
        float nearest = 0;
        float end = 0;                 // of the function's own pack, or its own
        bool scattered = false;        // others of them may be before the eye though the box is behind it
        float outlinedWithin = 0;      // 0: just the pack's usual outline limit
        std::optional<bool> hdLighting;
        uint32_t panelCar = 0;  // only while a replacement panel is attached
        bool temporary = false;  // HD 0x1b13f0, including thrown panels
        float outlineRange = 0;
    };
    std::optional<Ball> ball;
    std::optional<world::SeenFacing> facing;  // each view turns it for itself
    // On fire (0x90f30): a picture over all of it by where a plane goes through it. The first coordinate of a place p is plane . (p - middle) + offset, the
    // second along . v, v the place as its frame has it (the original's: `along` is turned with the pack all the same)
    struct Burn {
        Vec3 middle{}, plane{}, along{};
        float offset = 0;
        const pita::Object* texture = nullptr;
        bool ash = false;  // then without outline and shadow
    };
    std::optional<Burn> burn;
};

Posed::Burn burnOf(const world::SeenBurn& seen, const Transform& root);
// 0xde660: how a pack that is at `at` stands for this eye
physics::Pose turnedToEye(const world::SeenFacing& facing, const physics::V3& at, const physics::V3& eye);

Posed pose(const pita::Pack& pack, const Transform& place);
Posed poseFrames(const pita::Pack& pack, std::vector<Transform> frames, std::vector<Bent> bends = {});  // every frame at its place in the world
// The instances of a level or batch; those that hang on others come after them
std::vector<Posed> pose(const pita::Level& level);

inline std::array<float, 2> textureAt(const pita::Vertex& v) { return {static_cast<float>(v.uv[0]) / 512.0f, static_cast<float>(v.uv[1]) / 512.0f}; }

// A place of a shape, with its normal
struct ShapePoint {
    Vec3 position, normal;
};
// A thing whose shape is made anew for every picture: a film's. Both lists as long as the pack's first mesh has vertices and its outline
// has places, or empty: as in the file
struct Shaped {
    Posed thing;
    std::vector<ShapePoint> mesh, outline;
    std::vector<std::array<float, 2>> uv;  // of the mesh's vertices; empty: as in the file
};
// The outline's places of a pack's first mesh with their normals, each seen from its frame; none for a thing without an outline (0x11e270)
std::vector<ShapePoint> outlineAtRest(const pita::Pack& pack, const pita::Mesh& mesh);

class Scene {
public:
    explicit Scene(const Disc& disc);
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // From now on the things of this level; `data` stays as it is until the next one. A new frame has to come before a picture
    void use(const LevelData& data);

    // With each new picture, between two frames: the packs in it that were made during the match (0x182a60: what is cut in two gets meshes of its
    // own). They stay alive here until they are not among them any more; then their models go too, before another mesh can get their address
    void keep(std::span<const std::shared_ptr<const pita::Pack>> made);

    struct Look {
        Vec3 light{0.86f, 0.30f, -1.0f};  // light_dir of pita.psc
        Vec3 surroundings{};              // the level's own
        bool outlines = true, shadows = true;
        int samples = 1;                  // of a pixel, for what fades
        Drawing drawing = Drawing::Cartoon;
        uint32_t watched = 0;             // identity of what the view follows; 0: all that is cloaked is seen
        float pixel = 1;                  // as many of ours as one of the original's 480 lines is high: the pencil shades by that
        bool hdLighting = false;
        bool film = false;                // the HD version lights those with less contrast
        std::array<float, 28> signals{};  // 12 to 39: of the world
    };
    // What others draw into the same view (its place among the frame's uniforms), where the original does (0x10dc60)
    struct Others {
        std::function<void(uint32_t viewAt)> solid;  // after the packs' solid parts (0x12f4a0)
        std::function<void(uint32_t viewAt)> mixed;  // after the packs' parts that are mixed, before those that are added
        std::function<void(uint32_t viewAt)> added;  // after those
        std::function<void(uint32_t viewAt)> last;   // after the shadows
    };
    // Between Begin and End of a frame, one for each step of the simulation. `more`: things of this view alone
    // Shared by the views of one frame only. One entry per thing, empty before
    // its first view. Camera-facing things and arrows always get their own rows.
    using FrameRows = std::span<std::optional<uint32_t>>;
    void draw(std::span<const Posed> things, std::span<const Posed> more, const Camera& camera, const Look& look, int width, int height, const Others& others = {}, FrameRows shared = {});

    // As a film is drawn (0x14100): in the order of the list, whatever the distance: what is solid, all outlines at their full width, then what is
    // mixed or added. Without shadows. Not for pictures between two frames
    void draw(std::span<const Shaped> things, const Camera& camera, const Look& look, int width, int height);

    size_t missing() const { return missing_; }  // pictures
    size_t within() const { return within_; }    // outlines left out in the last draw() because the eye is in the thing

private:
    // The triangles of one material
    struct Part {
        uint32_t first = 0, count = 0;
        std::vector<gpu::Handle> pictures;  // none: plain colour. Several: a series, each instance has its own of them
        gpu::Handle ramp = 0;
        uint32_t sampler = 0;
        bool lit = true, across = false;  // across: the ramp doesn't follow the light
        bool whole = false;               // its picture has nothing to see through
        pita::TextureLook look;
        Vec3 hdOwn{};
        bool hdLit = true;
        float hdMost = 1e9f;  // no more light than this in HD's
        bool bothSides = false;
        // The second of two textures that is no ramp: Plastic and Pencil have it in place of the first (0x11f093)
        gpu::Handle other = 0;
        uint32_t otherSampler = 0;
        pita::TextureLook otherLook;
    };
    struct Model {
        gpu::Handle vertices = 0, indices = 0;
        std::vector<Part> parts;
        // The same shape with its positions joined: an outline has no gaps at the edges of a texture
        gpu::Handle outlineVertices = 0, outlineIndices = 0;
        uint32_t outlineCount = 0;
        float outlineScale = 1;
        uint32_t opacity = 0;  // a float or a signal
        std::vector<std::array<Vec3, 2>> boxes;  // middle and half of each frame, for what hides near the camera
        uint32_t vertexCount = 0, outlinePlaces = 0;  // as many in all pictures of a film
        // Walls and lids of its shadow, three corners for each edge and each face
        gpu::Handle shadow = 0;
        uint32_t walls = 0, lids = 0;
        float shadowLength = 0;
        bool hdCar = false;  // solid parts drawn after the car shadows
        std::array<float, 4> outlineColour{0, 0, 0, 1};
        const pita::Mesh* mesh = nullptr;
        mutable std::unique_ptr<const Inside> inside;  // made when an eye first comes near
    };
    const Model& model(const pita::Pack& pack, size_t mesh);
    // A draw without its vertices: how a part looks, and of an outline
    gpu::Draw partOf(const Posed& thing, const Part& part, const Look& look, float fading);
    gpu::Draw pencilPartOf(const Posed& thing, const Part& part, const Look& look, float fading);
    gpu::Draw burningPartOf(const Posed& thing, const Part& part, const Look& look, float fading);
    gpu::Draw outlineOf(const Posed& thing, const Model& model, const Look& look, float width, float fading, float inWorld) const;
    void makeShadow(const pita::Pack& pack, const pita::Mesh& mesh, Model& out);
    void makeOutline(const pita::Pack& pack, const pita::Mesh& mesh, Model& out);
    gpu::Handle texture(const std::string& name);

    void forget();
    static void destroy(const Model& model);

    struct RootBox {
        Vec3 centre, half;
        float extent;
    };
    const RootBox& rootBox(const pita::Pack& pack);

    const LevelData* data_ = nullptr;
    std::unordered_map<const pita::Pack*, RootBox> rootBoxes_;
    std::unordered_map<const pita::Mesh*, Model> models_;
    std::vector<std::shared_ptr<const pita::Pack>> made_;
    std::unordered_map<std::string, gpu::Handle> textures_;
    std::unordered_set<gpu::Handle> whole_;  // of these: without an alpha
    gpu::Handle ramp_ = 0, plasticRamp_ = 0, hdRamp_ = 0, hdPlasticRamp_ = 0;
    gpu::Handle directions_ = 0, white_ = 0, darken_ = 0;
    struct Programs {
        std::array<gpu::Handle, 2> still{}, bent{};  // the second of each may leave out samples or pixels (fade.glsl)
        gpu::Handle of(bool bends, bool holes) const { return (bends ? bent : still)[holes]; }
    };
    Programs mesh_, outline_, shadow_;
    uint16_t layout_ = 0, filmLayout_ = 0, shadowLayout_ = 0, shadowFilmLayout_ = 0, darkenLayout_ = 0;
    size_t missing_ = 0, within_ = 0;
    std::array<std::vector<uint32_t>, 256> around_;  // by Camera::view: the things that its eye was in at the last step
};

// 0x19dad0: a number that a file gives as it is or as a signal's number, here one of the world's (from the pack none reaches this)
float worldValue(uint32_t bits, const Scene::Look& look);
float valueOf(uint32_t bits, const Posed& thing, const Scene::Look& look);  // the thing's own, too
constexpr uint8_t kMixReference = 1, kCutOutReference = 0xde;  // more than 0 and 0xdd (0x1308a0)
// g_dxShadowTransparency (0x2a3034): so much of a surface's light is gone in the shadow
constexpr float kShadowDepth = 90.0f / 255.0f;

gpu::Sampler samplerOf(const pita::TextureLook& look);
gpu::Handle uploadPicture(const Image& image, const std::string& name);

}  // namespace rerun::view
