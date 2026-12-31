#pragma once
// What bodies are made of: the constant half that all copies of a thing share. Offsets in comments are those of the original's objects.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "physics/space.h"

namespace rerun::pita {
struct Object;
struct Pack;
}

namespace rerun::physics {

enum class ShapeKind : uint8_t { Point, Line, Hull, Plane };  // cld_point (a ball, by its radius), cld_line, cld_hull, cld_plane

// A convex piece of a frame's surface (cld_prim). It reaches `radius` past its points.
struct Shape {
    const pita::Object* source = nullptr;
    ShapeKind kind = ShapeKind::Point;
    f32 radius;                      // +08
    uint8_t material = 0;            // +0c, into Materials
    uint8_t priority = 0;            // +0d: whose contact handlers are asked first
    uint8_t type = 0;                // +0e
    uint8_t flags = 0;               // +0f
    // flags
    static constexpr uint8_t kRound = 0x02;     // the edge of its contacts turns with it instead of being looked for
    static constexpr uint8_t kManyPoints = 0x04;  // may rest on more than one point
    static constexpr uint8_t kPlain = 0x10;     // contacts go by the twelve directions of its extent alone
    static constexpr uint8_t kBends = 0x20;     // goes with the warp of its frame
    static constexpr uint8_t kSolid = 0x80;     // two of these, when fast, are looked at once more where they were (0x1b0c20)
    std::vector<uint32_t> messages;  // +10: objects of the pita pack that are sent off at a hard contact
    std::vector<V3> points;          // in the frame. Point: the one; Line: its middle and the half of it as a vector
    std::vector<V3> normals;         // Hull, +24: one for each point where the surface is meant to be round, else none
    f32 lineRadius;                  // Line, +2c: from 0.125 on it is a prism of six points round the line
};

enum class JointKind : uint8_t { Free, FreePoint, Slide, Ball, Universal, Hinge, Rigid, Player, Led };
// rt_dof_33, 30, 10, 03, 02, 01, 00, fps_player, 33_kin: the first digit counts the ways to move, the second the ways to turn

// A frame of the skeleton (l1_frame)
struct FrameData {
    std::string name;             // +10
    uint8_t parent = kNoParent;   // +29
    JointKind joint = JointKind::Rigid;  // +2d
    f32 mass, inverseMass;        // +14, +d0
    V3 inertia;                   // +18
    f32 gravity = 1.0;            // +24: how much of the gravity it feels
    uint8_t flags = 0, flags2 = 0;  // +30, +31
    Pose rest;                    // +34, +40: in the parent
    V3 jointOffset;               // +50
    uint8_t fixedPlace = 0;       // +28: hangs at `rest`; 0: the root, where the pack's place counts
    uint8_t tag = 0;              // +2a: what the frame is, for functions that look for one: 4 a wheel, 14 a trap door
    uint8_t follows = 0;          // +2b: a followed signal is 1 the joint's way, else its speed
    bool alongX = false;          // a slide goes along the frame's x, not z: the original's joint on a pack with the later games' axes
    uint8_t signal = 0;           // +2c: the signal that it follows, 0: none
    f32 damping;                  // +64: against the joint's speed
    f32 spring, gain;             // +68, +6c: how a joint follows a way or a speed
    f32 stiffness;                // +88: back to the joint's zero; only later versions have and use it (PS2 0x1789b0)
    std::array<std::array<f32, 2>, 3> ends{};  // +70: least and most angle about x, y, z; a slide's and a hinge's are the last
    static constexpr uint8_t kNoEnds = 4, kLight = 8, kDriven = 0x10;  // flags: turns without end; doesn't push back on its parent; its speeds come from outside
    std::vector<uint32_t> shapes;  // +0c: into PackData::shapes
    std::optional<std::array<V3, 2>> bends;  // middle and half of the box that its soft body bends in, where a match has another than the file
    f32 bundledMass, bundledInertia;  // +100, +fc: with everything that is fixed to it

    static constexpr uint8_t kNoParent = 0xff;
};

enum class PackKind : uint8_t { Scenery = 5, Car = 6, Outside = 7 };  // 7 takes no part in the simulation; more values exist

// How a pack takes part (+7a bits 5 and 6; 0x1a7f50)
enum class Mobility : uint8_t { AsData, Led, Moving, Fixed };

// The shared half of a pack (l1_pack)
struct PackData {
    const pita::Pack* source = nullptr;
    std::string name;
    std::vector<FrameData> frames;  // parents before children
    std::vector<Shape> shapes;
    PackKind kind = PackKind::Scenery;      // +3d
    Mobility mobility = Mobility::Moving;   // +3e bits 5, 6
    bool sleeps = true;                     // +46 bit 0
    bool startsAsleep = false;              // +46 bit 4
    bool laterSums = false;                 // what hangs on a frame counts as in the later versions
};

// Apply match settings before the mass and inertia of the frame tree are summed.
using BodyAdjustment = void (*)(PackData&);
PackData packData(const pita::Pack& pack, BodyAdjustment adjust = nullptr);

// Surfaces (materials.dat among the small files, 0x1b7790)
struct Materials {
    static constexpr size_t kGroups = 8;  // of each kind; the original's tables are as wide
    struct Material {  // 0x2c8978, at most 64 there
        std::string name;
        uint32_t friction = 0, bounce = 0, stick = 0;  // rows of the tables
        f32 ratio;             // +14: the file's word
        f32 damage;            // +18: how much of a hard contact's impulse is damage
        int32_t sound = 0, skidSound = 0;  // +0c, +10
    };
    using Table = std::array<std::array<f32, kGroups>, kGroups>;
    std::vector<Material> list;
    Table friction{}, bounce{}, stick{};  // 0x2c9178, 0x2c9278, 0x2c9078; the same both ways

    static Materials parse(std::string_view text);  // up to the tables; those of the sounds follow in the file
};

}  // namespace rerun::physics
