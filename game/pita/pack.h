#pragma once
// Object packs (.drp) and instances of them: batches (.drb) and levels (.drl).
// A pack holds the parts that all copies of a thing share: its frames (skeleton), one mesh, textures, sounds,
// collision shapes, behaviours and messages. Loader in the original: 0x182660 and 0x1c7550, instances 0x18d010 and 0x18d460.
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "io/byte_reader.h"
#include "math/transform.h"
#include "pita/classes.h"

namespace rerun::pita {

constexpr uint32_t kNothing = 0xffffffff;
using rerun::Quat;
using rerun::Vec3;

struct Reference {
    uint32_t index = kNothing;  // into the pack's (or the level's) list of objects
};
using References = std::vector<uint32_t>;

struct Value {
    std::string_view name;  // of a behaviour's field, else empty
    uint16_t offset = 0;    // in the original's object
    std::variant<Reference, References, std::vector<uint8_t>, std::string, int32_t, float, Vec3, std::array<float, 2>, bool> data;
};

struct Vertex {
    Vec3 position;
    std::array<int16_t, 3> normal;  // 32767 = 1
    uint8_t frame;  // moves with this frame of the pack
    uint8_t part;   // its MeshPart
    std::array<int16_t, 2> uv;  // 512 = 1
};

struct Triangle {
    std::array<uint16_t, 3> corner;
    uint16_t part;
};

// The triangles of one texture that move with the frames `frameBegin` to `frameEnd`
struct MeshPart {
    uint16_t id;
    uint16_t flags;  // bit 0: lit
    uint32_t unknown[2];
    uint32_t frameBegin, frameEnd;
    uint32_t vertexBegin, vertexEnd;
    uint32_t triangleBegin, triangleEnd;
    References textures;
};

// An edge: two positions and the faces beside it, counted from 1, the second one 0 at a rim. The first face has the positions in this order, the other one
// the other way round. A face: three positions and 1 for the back of an open sheet (0x11e270), else a number that is not known
struct OutlineEdge {
    std::array<uint16_t, 4> index;
};

// Joined positions with their edges and faces: for shadows [0] and outlines [1]
struct MeshOutline {
    std::vector<Vec3> positions;
    std::vector<OutlineEdge> edges;
    std::vector<OutlineEdge> faces;
    std::vector<uint32_t> frameCounts;  // positions per frame
};

struct Mesh {
    uint32_t flags = 0;               // +08
    std::array<uint8_t, 4> outlineColour{};  // blue, green, red, alpha
    float outlineScale = 1;
    float filmTime = 0;                // +1c: of a film's picture (0x1294b0)
    uint32_t opacity = 0x3f800000;  // +20, how much covers, 1 all of it: a float, or a signal, see signalNumber
    static constexpr uint32_t kNoOutline = 0x08000000, kOwnOutlineScale = 0x40000000, kOwnOutlineColour = 0x80000000;
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<MeshPart> parts;
    std::array<MeshOutline, 2> outlines;
    std::vector<uint16_t> strip;
};

struct FramePose {
    Vec3 position{};
    Quat rotation{1, 0, 0, 0};
};

// SLES_515.54 0x1c9400. A compact turn is the rotation axis times
// the angle in radians. Keep it until the simulation makes a quaternion.
struct CompactPose {
    Vec3 position, turn;
};

struct PoseKey {
    float time;
    std::vector<FramePose> poses;
    std::vector<CompactPose> compact;
};

struct KeyFrames {
    std::vector<uint32_t> frames;  // which frame each pose belongs to; empty: in order
    std::vector<PoseKey> keys;
};

struct Object {
    const ClassInfo* info = nullptr;  // null: an empty place or an object that this program does not have
    const BehaviourClass* behaviour = nullptr;
    std::string name;
    std::vector<Value> values;
    std::shared_ptr<Mesh> mesh;
    std::shared_ptr<KeyFrames> keyFrames;
    std::vector<std::string> factoryPacks;

    const Value* find(uint16_t offset) const;
    const Value* find(std::string_view field) const;
    // Values of a class's own fields; throw when the object has no such field
    uint32_t word(uint16_t offset) const;
    float number(uint16_t offset) const;
    uint8_t byte(uint16_t offset) const;
    const std::string& text(uint16_t offset) const;
    const References& references(uint16_t offset) const;
};

// One frame of a pack's skeleton (l1_frame)
struct Frame {
    uint32_t object = 0;
    std::string name;
    uint8_t parent = kNoParent;
    uint8_t motion = 0;  // which rt_dof an instance gets: index of kMotionClasses
    uint8_t flags = 0;
    FramePose rest;  // in the parent frame
    float mass = 0;

    static constexpr uint8_t kNoParent = 0xff;
};

// rt_dof_33, 30, 10, 03, 02, 01, 00, fps_player, 33_kin (0x2b0e54)
extern const std::array<uint8_t, 9> kMotionClasses;

// GameCube is only a way to read its files: a pack is never of it (gamecube.h)
enum class Layout { Xbox, Overdrive, HD, GameCube };

struct Pack {
    Layout layout = Layout::Xbox;
    std::string name;  // l1_pack's own name: batches refer to it
    uint8_t version = 0;
    uint8_t flags = 0;
    bool gameCube = false;  // the Xbox's in everything but its shapes and pictures (gamecube.h)
    std::vector<Object> objects;
    uint32_t root = kNothing;  // the l1_pack object
    std::vector<Frame> frames;
    std::vector<uint32_t> functions;  // objects of the shared halves of behaviours, in order
    std::vector<const Mesh*> meshes;  // the finest first, or the pictures of a film (0x1294b0)
    const Mesh* mesh = nullptr;       // the first of them

    // Which mesh is drawn (0x129df0): the first up to `finest`, then `coarser` steps for each metre
    struct Distances {
        float finest = 0, coarsest = 0, coarser = 0;
        float end = 0;  // nothing is drawn from here on
    } distances;
    // +45: its meshes are the pictures of a film, whose time is this signal of the instance (1 to 4); 0: they are sizes
    uint8_t film = 0;
    // The two pictures that make the one for `time`, the second one's share is between their filmTimes. A picture at 0 is the shape at
    // rest and does not belong to the film (0x1294b0)
    std::array<size_t, 2> filmPictures(float time) const;
    bool hidesNear = false;  // +46, 0x40: loose pieces are not drawn while the camera is in one (0x129710)
    std::shared_ptr<const Pack> shown;  // drawn in place of this one, with the same frames
    float shadowLength = 0;  // +84: how far behind it its shadow comes to a point (0x116130); 16: that, or by its size (0x182160)

    const Object& packObject() const { return objects.at(root); }

    // Under the original rules, only in the later versions' packs (pita/original.h): values of functions in the Xbox's layout, by object; functions
    // that only the Xbox's pack has, with the number of functions before each; and those that only the later one has
    bool original = false;
    bool later = false;  // the same the other way round: an Xbox pack with the later one's
    uint32_t engine = kNothing;  // the engine's number, in the list of objects; behind it come those that were made here. Nothing: the first one behind the list
    // Before objects are added to a list that the file has filled: whatever names the engine there goes on doing so
    void keepEngine() {
        if (engine == kNothing) engine = static_cast<uint32_t>(objects.size()), objects.emplace_back();
    }
    std::vector<std::pair<uint32_t, Value>> originals;
    struct Added {
        uint32_t object = 0;
        size_t at = 0;
        bool asleep = false;  // switched off in the files
    };
    std::vector<Added> added;
    std::vector<uint32_t> dropped;
    // What the Xbox's has otherwise of the body: world/match_body.cpp
    struct OtherFrame {
        uint32_t frame = 0;
        std::array<float, 8> numbers{};  // mass, inertia, gravity, damping, spring, gain
    };
    struct OtherJoint {
        uint32_t frame = 0;
        std::array<uint8_t, 5> kind{};  // physics::JointKind, flags, flags2, follows, signal
    };
    struct OtherShape {
        uint32_t frame = 0, object = 0;
        std::array<uint8_t, 5> kind{};  // physics::ShapeKind, material, priority, type, flags
        std::vector<float> numbers;     // radius, line radius, points
        std::vector<uint32_t> messages;
    };
    std::vector<OtherFrame> otherFrames;
    std::vector<OtherJoint> otherJoints;
    std::vector<OtherShape> otherShapes;  // instead of all of its own
    bool noShapes = false;                // and nothing at all
    Vec3 moved{};                         // of a car: what is on its root frame lies so much further than in the file
};

Pack readPack(Bytes file, Layout layout = Layout::Xbox);

// A float whose upper 24 bits are all set is the number of a signal (0x19dad0): 1 to 11 of the thing it belongs to, 12 and up of
// the world. 0 for a float
constexpr uint32_t signalNumber(uint32_t bits) { return bits >= 0xffffff00 ? bits & 0xff : 0; }

// Text and look of a texture object
struct TextureLook {
    enum class Blend : uint8_t { None = 0, Add = 1, Mix = 2, CutOut = 3 };  // 0x1308a0
    Vec3 dark{}, light{};  // +08: light of its own; +14: colour without a picture
    uint32_t brightness = 0x3f800000, cover = 0x3f800000;  // +30, +34: times its own light, times its alpha; floats or signals
    std::string file;      // empty: plain colour
    uint32_t flags = 0;    // +3c

    Blend blend() const { return static_cast<Blend>(flags >> 24 & 3); }
    bool hasOwnAlpha() const { return flags & 1; }     // of an Add texture: covers what is behind it
    bool noSmallerSizes() const { return flags & 4; }
    uint32_t addressU() const { return flags >> 4 & 3; }  // 0 again and again, 1 clamped, 2 mirrored, 3 border (0x27f6d8)
    uint32_t addressV() const { return flags >> 6 & 3; }
    bool isRamp() const { return flags & 0x800; }      // as a part's second texture: its own ramp of light
    // A ramp is laid out by the light only if its name begins so (0x1289c0: the level's pictures are made before a texture could say what it is).
    // Any other stays a plain picture that lies across the light: on the gates of a race and the flames of the boosters
    bool followsLight() const { return file.starts_with("xshade"); }
    bool onlyBehind() const { return flags & 0x1000; }  // shows where something else is in front of it
};
TextureLook textureLook(const Object& texture);

// ---- Instances ----

struct MotionState {
    std::array<Vec3, 2> turnAndMove{};  // speeds or angles by the kind of motion
    std::array<float, 2> value{};
    float extra = 0;
};

struct Instance {
    const Pack* pack = nullptr;
    FramePose pose;            // of the root frame, in the world or in the parent's frame
    uint32_t packedTurn = 0;   // the same turn as the file has it
    uint32_t parent = kNothing;  // instance it hangs on
    uint8_t parentFrame = 0;
    uint32_t firstObject = 0;  // its place in the level's object list: itself, then frame and motion in pairs, then functions
    std::vector<MotionState> motions;  // one per frame
};

struct LevelRecord {
    uint32_t reference = kNothing;
    std::array<uint8_t, 2> bytes{};
    std::array<uint32_t, 4> words{};
};

struct SpeedLine {
    Vec3 from, to;
    uint8_t frame;
};

struct InstanceObject {
    const ClassInfo* info = nullptr;
    const BehaviourClass* behaviour = nullptr;
    uint32_t instance = kNothing;
    std::vector<Value> values;
    bool switchedOff = false, debug = false;  // the two states of a function (+9, bits 1 and 3)
    std::vector<SpeedLine> speedLines;
    std::vector<LevelRecord> levelRecords;
    std::vector<References> levelLists;  // pairs per mode, including the extra modes in later editions
};

struct Level {
    std::vector<Instance> instances;
    std::vector<InstanceObject> objects;
};

// As the original counts them (0x2bed68); its menu has them the other way round
enum class GameMode : uint8_t { Flags, Race, Smacks };
constexpr size_t kGameModes = 3;

// What the level's own object says (0x185a80 puts it to use when the level starts)
struct LevelSettings {
    Vec3 middle{}, half{};  // its room
    Vec3 surroundings{};  // light from everywhere, red, green, blue: takes the place of ambient_r, _g, _b
    Vec3 gravity{};
    float farthest = 0;  // that the camera sees
    // Objects of the level that a mode does without: things that are not put up, messages that lose their target
    std::array<References, kGameModes> without, silent;
    // What it types into the console at its start (+10, rtm_text): light_dir, background_color, introCameraC, SetReverb
    std::vector<std::string> commands;
    std::optional<Vec3> light;           // light_dir: where the light goes to
    std::optional<uint32_t> background;  // 0xRRGGBB
    std::optional<uint32_t> echo;        // SetReverb: which room (low four bits), how loud (the rest)
    std::optional<Vec3> openingFrom;     // introCameraC: where the camera is before it goes to the first driver
};
LevelSettings levelSettings(const Level& level);

// Finds a loaded pack by its own name
using PackFinder = std::unordered_map<std::string, const Pack*>;

Level readBatch(Bytes file, const PackFinder& packs);
Level readLevel(Bytes file, const PackFinder& packs);

}  // namespace rerun::pita
