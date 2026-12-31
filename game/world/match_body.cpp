#include "world/match_body.h"
#include "world/match_bridge.h"
#include "world/match_pack.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <span>

#include "io/text.h"
#include "physics/solid.h"
#include "pita/pack.h"
#include "world/state_hash.h"

namespace rerun::world {

// Match the source geometry as well as the name. Shapes of replacement
// packs and pieces made during play must keep their own dimensions.
uint64_t shapeSum(const physics::PackData& body) {
    StateHash h;
    for (const auto& s : body.shapes) {
        h.add(static_cast<uint8_t>(s.kind));
        h.add(static_cast<uint32_t>(s.points.size()));
        h.add(static_cast<uint32_t>(s.normals.size()));
        h.add(s.radius);
        h.add(s.lineRadius);
        h.add(s.material);
        h.add(s.type);
        h.add(s.priority);
        h.add(s.flags);
        for (const auto& p : s.points) h.add(p);
        for (const auto& n : s.normals) h.add(n);
    }
    return h.value();
}

namespace {

using physics::PackData;
using physics::V3;

// DS2 projectile pairs, Xbox USA to HD Europe. Only replace the measured shapes.
// Keep the original object's links and the local messages of the projectile.
void projectile(PackData& body) {
    if (body.shapes.size() != 1 || body.frames.empty()) return;
    auto& root = body.frames.front();
    auto& shape = body.shapes.front();
    const auto is = [&](std::string_view name, uint64_t before) {
        return sameText(body.name, name) && shapeSum(body) == before;
    };
    const auto ball = [&](float mass, float gravity, float radius, uint8_t material) {
        root.gravity = gravity;
        root.mass = mass;
        root.inverseMass = 1.0 / mass;
        const float inertia = mass * 0x1.62b958p-1f;
        root.inertia = {inertia, inertia, inertia};
        shape.radius = radius;
        shape.material = material;
        shape.flags = 0;
        shape.kind = physics::ShapeKind::Point;
        shape.normals.clear();
        shape.points = {{}};
    };
    if (is("jhMortarShell", 0xbd8249cf4419f9c0ULL)) {
        ball(512, 10, 0.5f, 28);
    } else if (is("jhPineappleGrenade", 0xce5d81b93a78f6d2ULL)) {
        ball(512, 1, 0.5f, 8);
        shape.kind = physics::ShapeKind::Line;
        shape.flags = 132;
        shape.points = {{0, 0, 0.125}, {0, 0, 0.5}};
    } else if (is("jhClusterBomb", 0xe150e7701983fb10ULL)) {
        ball(128, 1, 0.375f, 0);
    } else if (is("jhNuclearMine", 0x722246a7e21015d3ULL)) {
        shape.kind = physics::ShapeKind::Line;
        shape.material = 0;
        shape.flags = 132;
        shape.radius = 0.75f;
        shape.normals.clear();
        shape.points = {{}, {0, 0, 0.5}};
    } else if (is("jhSeekerMissile", 0x4dfc5ecf8d204c55ULL)) {
        // The seven vertices of the later hull are a subset of the original's.
        const auto original = shape.points;
        shape.points.clear();
        shape.normals.clear();
        for (int i : {13, 17, 15, 1, 10, 4, 3}) shape.points.push_back(original[i]);
        shape.radius = 0.25f;
    } else if (is("jhRocketBooster", 0xb3e523b51f929a9dULL)) {
        root.gravity = 1;
    } else if (is("jhTommyGunBullet", 0x9897858dc59e37adULL) || is("jhGatlingGunBullet0", 0xe50dffbbd6fe561dULL) ||
               is("jhGunshipBullet", 0x08db97940b6d7cadULL)) {
        root.mass = root.inverseMass = 1;
        root.inertia = {1, 1, 1};
    } else if (shape.flags == physics::Shape::kPlain && shape.kind == physics::ShapeKind::Point &&
               (is("jhExplosionMortar", 0x0ca234441219547cULL) || is("jhExplosionMissile", 0xfb2d6a21544b7120ULL) ||
                is("jhExplosionGrenade", 0xf216299fdd7aa3e8ULL) || is("jhExplosionClusterBomb", 0x87f419876ae04e2cULL) ||
                is("jhExplosionRocketBooster", 0x9849b49560cb31b4ULL) || is("jhExplosionNuclear", 0x677c900850d7fbcdULL) ||
                is("jhExplosionCrossbow", 0x0b02e753db108118ULL) || is("jhExplosionTnt", 0x190ebf8bb7d56a4bULL))) {
        // PS2 0x2b9f80 queries once. The Xbox sensor would also trigger other contact handlers.
        root.shapes.clear();
        body.shapes.clear();
    }
}

// The Xbox and PS2 files round corners to the grid of 1/32, the PS3's cut them off towards zero. One bit for each coordinate of a pack's shapes in
// their order, the lowest first: set, and it lies one step further out. A corner that was cut to 0 may have been on either side: `below` has those
// that go under it. Made by a program from the PS2 and PS3 files
struct GridChange {
    std::string_view name;
    uint64_t before;
    std::span<const uint64_t> bits;
    std::span<const uint32_t> below;
};

#include "world/cut_corners.inc"

// Six single shapes in the shared and arena packs differ outside the
// 1/32 rounding rule. Keep the local frame, messages and object links.
void singleShape(PackData& body) {
    if (body.shapes.size() != 1) return;
    auto& s = body.shapes.front();
    const auto is = [&](std::string_view name, uint64_t before) {
        return sameText(body.name, name) && shapeSum(body) == before;
    };
    if (is("dwWeaponHammer", 0xba2b11fbf08ed36cULL)) {
        s.points.front() = {-0.4188132584, -1.179824591, 4.740774632};
    } else if (is("dpWeaponAxe0", 0xd5b85ca776ad22ceULL)) {
        s.points.front() = {0.02498695999, -0.3606330454, s.points.front().z};
    } else if (is("dwSmokeTrailer", 0x679b4a1044be6cc9ULL)) {
        s.radius = 0.225f;
    } else if (is("dwMortarShell", 0x47f50ec875388108ULL)) {
        s.radius = 0.5f;
        s.material = 28;
        s.flags = 0;
    } else if (is("dpIceCube", 0xddb7288e187d24c8ULL)) {
        s.material = 0;
        for (auto& p : s.points) {
            p.x -= std::copysign(0.09375, p.x.value());
            p.y -= std::copysign(p.z < 0 ? 0.0625 : 0.09375, p.y.value());
            p.z -= std::copysign(0.0625, p.z.value());
        }
    } else if (is("mxDirArrowR", 0x44379fedf70c7199ULL)) {
        s.kind = physics::ShapeKind::Line;
        s.radius = 0.375f;
        s.material = 3;
        s.priority = 50;
        s.points = {{}, {0.5, 0, 0}};
    }
}


void cutCorners(PackData& body) {
    if (body.shapes.empty()) return;
    const auto named = std::ranges::equal_range(kCutCorners, lowerText(body.name), {}, &GridChange::name);
    if (named.empty()) return;
    const uint64_t sum = shapeSum(body);
    const auto change = std::ranges::find(named, sum, &GridChange::before);
    if (change == named.end()) return;
    size_t bit = 0;
    for (auto& shape : body.shapes)
        for (auto& p : shape.points)
            for (int axis = 0; axis < 3; ++axis, ++bit)
                if ((change->bits[bit / 64] >> (bit % 64)) & 1u)
                    p[axis] += std::ranges::binary_search(change->below, bit) ? -0.03125 : std::copysign(0.03125, p[axis].value());
}

#include "world/frame_changes.inc"

void adjustFrames(PackData& body) {
    for (const auto& change : kFrames) {
        if (!sameText(body.name, change.name) || change.index >= body.frames.size()) continue;
        auto& f = body.frames[change.index];
        StateHash h;
        h.add(f.rest);
        h.add(f.jointOffset);
        h.add(f.inertia);
        h.add(static_cast<uint8_t>(f.joint));
        if (h.value() != change.before) continue;
        if (change.name == "dwmortarshell") {
            if (f.mass != 128) continue;
            f.mass = 512;
            f.inverseMass = 1.0 / f.mass;
        } else if (change.name == "dwexplode1" && f.gravity == 1 && f.damping == 0) {
            f.gravity = 0;
            f.damping = 128;
        }

        const auto shift = [](physics::f32& component, int delta) {
            component = std::bit_cast<float>(std::bit_cast<uint32_t>(component.value()) + static_cast<uint32_t>(delta));
        };
        shift(f.rest.turn.w, change.offset[3]);
        for (int i = 0; i < 3; ++i) {
            shift(f.inertia[i], change.inertia);
            shift(f.rest.position[i], change.offset[i]);
            shift(f.rest.turn.axis(i), change.offset[4 + i]);
            shift(f.jointOffset[i], change.offset[7 + i]);
        }
        // The sheep bomber's chest loses the three translations on HD.
        if (change.ball) f.joint = physics::JointKind::Ball;
    }
}

// PS2 0x17a3b0 and 0x167e00. For a car the picture box also takes in the ordinary collision shapes of the same frame.
V3 carCentre(const PackData& car, const physics::Box& box) {
    V3 low = box.centre - box.half, high = box.centre + box.half;
    for (uint32_t index : car.frames.front().shapes) {
        const physics::Shape& shape = car.shapes[index];
        if (shape.type != 0) continue;
        std::array<V3, 6> room;
        const auto points = physics::spanOf(shape, room);
        if (points.empty()) continue;
        V3 a = points.front(), b = a;
        for (const V3& p : points)
            for (int i = 0; i < 3; ++i) a[i] = std::min(a[i], p[i]), b[i] = std::max(b[i], p[i]);
        const V3 centre = (a + b) * 0.5, half = (b - a) * 0.5 + V3{shape.radius, shape.radius, shape.radius};
        for (int i = 0; i < 3; ++i) {
            low[i] = std::min(low[i], physics::f32(centre[i] - half[i]));
            high[i] = std::max(high[i], physics::f32(centre[i] + half[i]));
        }
    }
    return (low + high) * 0.5;
}

struct Wheels {
    float radius, front, back, left, right, height;
};

struct CarContact {
    std::string_view original, later;
    int inertia;  // change from Xbox to HD in each positive float word
    uint64_t xboxShape, ps2Shape, hdShape;
    Wheels xbox, hd;
};

// Positions of the ground contacts in the car's frame. The offsets
// from a symmetric rectangle matter, even on level ground.
constexpr CarContact kCars[] = {
    {"rhkungpow", "jhflemming", 1,
     0x72580dd2d47796efULL, 0x267b7c3af5f6ecefULL, 0xd731d25efcd8d9bbULL,
     {1, 1.837f, -1.837f, 1.05f, -1.05f, -0.65f}, {0.75f, 2, -2, 1.25f, -1.25f, -1.375f}},
    {"rhbt", "jhbtbruno", 0,
     0x442a8ac42e9ae48fULL, 0xf5974688e0093977ULL, 0x2ade5a8d0461cfb7ULL,
     {1, 1.2f, -1.2f, 0.63f, -0.63f, -0.55f}, {1, 1.1862f, -1.213800073f, 0.624f, -0.636f, -0.302000165f}},
    {"rhshtumpy", "jhsinder", 9705438,
     0xc4304332207fb8a3ULL, 0x4e719fdc36fb2957ULL, 0x18f7a3a98a0299e3ULL,
     {1, 0.892f, -0.892f, 0.787f, -0.787f, -0.387f}, {1, 0.892f, -0.892f, 0.787f, -0.787f, -0.3245f}},
    {"rhrodzilla", "jhtwrecks", 1,
     0xf88a9cdc3a2c2743ULL, 0x291384525becb30fULL, 0x19c9ab7303dbb723ULL,
     {1, 1.2433822f, -1.3066177f, 0.94428295f, -0.955717f, -0.66968644f}, {1, 0.743382216f, -1.806617737f, 0.944282949f, -0.955717027f, -0.763436437f}},
    {"rhskully", "jhviolet", 0,
     0xc4e7a543d6b71ff3ULL, 0xf04786e95b7d5db7ULL, 0xe9a339d505d9c6e7ULL,
     {0.875f, 1.5f, -1.5f, 0.88f, -0.88f, -0.7f}, {1, 1.3125f, -1.3125f, 0.875f, -0.875f, -0.704374969f}},
    {"rhdominique", "jhdominique", 6118374,
     0x82c9f9c2d4a9f55dULL, 0x7b2eabcbb4f05f41ULL, 0xea1ee8e41c7839f5ULL,
     {1, 1.17f, -1.26f, 0.855f, -0.855f, -0.18f}, {1, 1.17f, -1.26f, 0.855f, -0.855f, -0.430053711f}},
    {"rhbrain", "jhbrain", -1,
     0x37ffeeee02dbf374ULL, 0x887376e9e8d284dfULL, 0x49e64c54ba960978ULL,
     {1, 2.5f, -1.25f, 1.25f, -1.25f, -0.52f}, {1, 2.1875f, -1.5625f, 1.25f, -1.25f, -0.52f}},
    {"rhwackula", "jhcountearl", 1,
     0x7271302bbf57b4fdULL, 0x5dc9a0c327fad11fULL, 0x0363bea26b7c24ecULL,
     {0.75f, 1.5400001f, -1.66f, 0.975f, -0.975f, -0.32999998f}, {0.75f, 2.04f, -1.16f, 0.975f, -0.975f, -0.58f}},
    {"rhchuck", "jhwhackangus", -6873226,
     0x625dca6d191825feULL, 0xb9700b99115b0d89ULL, 0x14733e244b374ff1ULL,
     {1.5f, 1.39f, -1.15f, 0.9f, -0.9f, -0.05f}, {1.5f, 1.27f, -1.27f, 0.9f, -0.9f, -0.05000007153f}},
    {"rhfowlmouth", "jhfowlmouth", 1,
     0x1cd86e4b6ae12551ULL, 0x197153a0bb7ae483ULL, 0x6ee6a33f0d837ac9ULL,
     {1, 1.77f, -1.63f, 0.65f, -0.65f, -0.5f}, {0.75f, 1.67f, -1.73f, 0.65f, -0.65f, -0.75f}},
};

void ps2Hull(PackData& body, std::string_view name) {
    auto& hull = body.shapes.front();
    if (name == "jhtwrecks") {
        hull.radius -= 0.25;
        for (auto& p : hull.points) p.z += 0.09375;
    } else if (name == "jhviolet") {
        hull.radius -= 0.25;
        for (auto& p : hull.points) {
            p.y *= 1.5;
            p.z += 0.25;
        }
    } else if (name == "jhcountearl") {
        for (auto& p : hull.points) p.x = std::copysign(2.0, p.x.value());
    }

    if (name == "jhbrain") {
        // Both Xbox and HD have one front contact and two rear ones.
        body.frames.front().shapes.pop_back();
        body.shapes.pop_back();
    }
}

// Changes to the Xbox hull in units of the local frame. Reversing
// the direction restores the original car from the HD dimensions.
void changeHull(PackData& body, const CarContact& car, bool overdrive) {
    auto& root = body.frames.front();
    const int sign = overdrive ? 1 : -1;
    if (car.later == "jhdominique") {
        root.mass += sign * 512;
        root.inverseMass = 1.0 / root.mass;
    }
    for (int i = 0; i < 3; ++i) {
        const auto word = std::bit_cast<uint32_t>(root.inertia[i].value());
        root.inertia[i] = std::bit_cast<float>(word + static_cast<uint32_t>(sign * car.inertia));
    }

    auto& hull = body.shapes.front();
    if (car.later == "jhflemming") hull.radius += sign * 0.375;
    if (car.later == "jhviolet") hull.radius -= sign * 0.125;
    if (car.later == "jhwhackangus") hull.points.front().y = overdrive ? 0.0041f : 0;
    for (auto& p : hull.points) {
        if (car.later == "jhflemming") {
            p.x -= sign * std::copysign(0.25, p.x.value());
            p.y -= sign * std::copysign(0.25, p.y.value());
            p.z -= sign * 0.65625;
        } else if (car.later == "jhbtbruno") {
            if (p.y < 0) p.y -= sign * 0.03125;
            p.z += sign * 0.25;
        } else if (car.later == "jhsinder") {
            p.z += sign * 0.0625;
        } else if (car.later == "jhtwrecks") {
            p.x -= sign * 0.5;
            p.z -= sign * 0.09375;
        } else if (car.later == "jhviolet") {
            p.x -= sign * std::copysign(0.125, p.x.value());
            p.y -= sign * std::copysign(0.125, p.y.value());
            p.z += sign * 0.09375;
        } else if (car.later == "jhdominique") {
            p.z -= sign * 0.15625;
        } else if (car.later == "jhbrain") {
            p.x -= sign * 0.3125;
        } else if (car.later == "jhcountearl") {
            p.x += sign * 0.5;
            p.z -= sign * 0.25;
        } else if (car.later == "jhfowlmouth") {
            p.x -= sign * 0.09375;
        }
    }
}

bool matchCar(PackData& body, const CarContact& car, bool overdrive) {
    const auto layout = body.source->layout;
    const bool xbox = layout == pita::Layout::Xbox, ps2 = layout == pita::Layout::Overdrive;
    if (!sameText(body.name, xbox ? car.original : car.later) || body.frames.empty()) return false;
    if (body.frames.front().shapes.size() != body.shapes.size()) return false;
    if (shapeSum(body) != (xbox ? car.xboxShape : ps2 ? car.ps2Shape : car.hdShape)) return false;
    if (ps2) {
        adjustFrames(body);
        ps2Hull(body, car.later);
    }
    if (xbox || !overdrive) changeHull(body, car, overdrive);

    const auto& c = overdrive ? car.hd : car.xbox;
    const auto point = [&](size_t i, float x, float y, float z) {
        auto& s = body.shapes[i];
        s.radius = c.radius;
        s.points.front() = {x, y, z};
    };
    if (car.later == "jhbrain") {
        point(1, c.front, 0, c.height);
        point(2, c.back, c.left, c.height);
        point(3, c.back, c.right, c.height);
    } else {
        point(1, c.front, c.left, overdrive && car.later == "jhcountearl" ? -0.5f : c.height);
        point(2, c.front, c.right, c.height);
        point(3, c.back, c.left, c.height);
        point(4, c.back, c.right, c.height);
    }
    return true;
}

}  // namespace

// The box of a car's picture before pita::makeLater moved it
static physics::Box asInFile(const PackData& body, physics::Box box) {
    if (body.source->layout == pita::Layout::Xbox) box.centre -= V3(body.source->moved);
    return box;
}
constexpr double kSame = 1e-10;

// PS2 0x17c0e0, HD 0x238630. A zero pack middle takes the root box's centre.
// The Xbox meshes have different bounds. Match the original centre too so replacements keep their own.
V3 overdriveMiddle(const PackData& body, const physics::Box& own) {
    if (body.kind != physics::PackKind::Car) return own.centre;
    if (body.source->layout != pita::Layout::Xbox) return carCentre(body, own);
    const V3 centre = carCentre(body, asInFile(body, own));
    struct Change {
        std::string_view car;
        V3 original, hd;
    };
    static constexpr Change changes[] = {
        {"rhBrain", {0.7083244324, -0.03125, 0.0569409132}, {0.4375, -0.03125, 0}},
        {"rhBT", {0.4412984848, -0.007962703705, 0.3981468678}, {0.5625, -0.015625, 0.4749999642}},
        {"rhChuck", {0.2474999428, 0.0001294612885, 0.5068762302}, {0.25, 0.004099994898, 0.2249999642}},
        {"rhDominique", {-0.05245065689, 0, 0.1150189042}, {0, 0, 0.25}},
        {"rhFowlMouth", {0, 0, -0.03238546848}, {}},
        {"rhKungPow", {-0.0004692077637, 0, 0.1078872681}, {}},
        {"rhShtumpy", {0.151881516, 0, 0.04992312193}, {0, 0, 0.08799999952}},
    };
    for (const auto& change : changes)
        if (sameText(body.name, change.car) && squared(centre - change.original) < kSame) return change.hd;
    return carCentre(body, own);
}

// HD 0x2bbaf0 uses the bottom of the root box at a start. Match the
// paired stock boxes measured in DS2 and leave changed bounds alone.
physics::f32 overdriveClearance(const PackData& body, const physics::Box& own) {
    const physics::f32 clearance = own.half.z - own.centre.z;
    if (body.kind != physics::PackKind::Car || body.source->layout != pita::Layout::Xbox) return clearance;
    struct Change {
        std::string_view name;
        physics::f32 centre, half, hd;
    };
    static constexpr Change changes[] = {
        {"rhSkully", 0.193994522095, 1.25604104996, 1.20000004768},
        {"rhBT", 0.398146808147, 1.4489171505, 0.800000071526},
        {"rhShtumpy", 0.0315665602684, 0.93172031641, 0.824000000954},
        {"rhDominique", 0.111893922091, 0.813106060028, 0.930000007153},
        {"rhFowlMouth", -0.104169309139, 0.898101627827, 1},
        {"rhKungPow", 0.545775592327, 1.0449988842, 1.625},
        {"rhChuck", 0.506876289845, 1.58346605301, 1.05000007153},
        {"rhRodzilla", 0, 1.19333410263, 1.35000002384},
        {"rhWackula", 0.329942107201, 0.829942107201, 0.75},
    };
    const auto box = asInFile(body, own);
    const auto same = [](double a, double b) { return (a - b) * (a - b) < kSame; };
    for (const auto& c : changes)
        if (same(box.centre.z, c.centre) && same(box.half.z, c.half) && sameText(body.name, c.name)) return c.hd;
    return clearance;
}

// Places of rtf_mount, measured on the paired Xbox USA and HD Europe cars in DS2: 2, 4, 5, 6 and 11 first.
// The two editions have the same rotation and parent.
V3 overdriveMount(std::string_view name, const V3& position) {
    struct Change {
        std::string_view car;
        V3 original, hd;
    };
    static constexpr Change changes[] = {
        {"rhbrain", {2.022000074, 0, 0.3819999993}, {1.709500074, 0, 0.3819999993}},
        {"rhbt", {1.289999962, 0, 0.7400000095}, {1.276199937, -0.006000000052, 0.9879997969}},
        {"rhchuck", {1.664999962, 0, 0.4609999955}, {1.664999962, 0.00410000002, 0.4609999955}},
        {"rhdominique", {1.350000024, 0.06300000101, 0.5}, {1.318725586, 0.00048828125, 0.125}},
        {"rhfowlmouth", {1.5, 0, 0.25}, {1.399999976, 0, 0.25}},
        {"rhkungpow", {1.3125, 0.07349999994, 0.5899999738}, {1.3125, 0.07349999994, 0.001349974191}},
        {"rhskully", {1.399999976, 0.07999999821, 0.9380000234}, {1.225000024, 0.0700000003, 0.6019999981}},
        {"rhshtumpy", {1.238999844, 0, 0.6949999332}, {1.238999963, 0, 0.6324999928}},
        {"rhwackula", {1.590000033, 0.0700000003, 0.6499999762}, {2.090000153, 0.0700000003, 0.3999999762}},
        {"rhbrain", {-1.347924232, -0.02766756527, -0.2637107968}, {-1.660424232, -0.02766756527, -0.2637107968}},
        {"rhbt", {-1.600000024, 0.009999999776, 0.4700000286}, {-1.613800049, 0.003999999724, 0.7180002928}},
        {"rhchuck", {-1.427000046, 0, 0.2220000029}, {-1.427000046, 0.00410000002, 0.2220000029}},
        {"rhdominique", {-1.844999909, 0, 0.09999999404}, {-1.844999909, 0, -0.2125244141}},
        {"rhfowlmouth", {-1.700000048, 0, -0.1124999523}, {-1.800000072, 0, -0.1124999523}},
        {"rhkungpow", {-2.625, 0, 0.01249998808}, {-2.75, 0, -0.5766500831}},
        {"rhshtumpy", {-1.448999882, 0, -0.08200001717}, {-1.448999882, 0, -0.01950001717}},
        {"rhskully", {-2.299999952, 0, 0.3624999523}, {-2.012500048, 0, 0.09843745828}},
        {"rhwackula", {-2.75, 0, 0}, {-2.25, 0, -0.25}},
        {"rhbrain", {0.3170757294, 1.187332511, -0.3162108064}, {0.00457572937, 1.187332511, -0.3162108064}},
        {"rhbrain", {0.3170757294, -1.242667556, -0.3162108064}, {0.00457572937, -1.242667556, -0.3162108064}},
        {"rhbrain", {-1.475000024, 0, 0.125}, {-1.787500024, 0, 0.125}},
        {"rhbt", {-0.1125000045, 0.9000000358, -0.125}, {-0.1263000071, 0.8940000534, 0.1230000257}},
        {"rhbt", {-0.1099999994, -0.8999999762, -0.1200000048}, {-0.123800002, -0.9059999585, 0.1280001402}},
        {"rhbt", {-1.125, 0, 0.7400000095}, {-1.138800025, -0.006000000052, 0.9879997969}},
        {"rhchuck", {0.3142284155, 0.7322804928, 0.01547634602}, {0.3142284155, 0.7363805175, 0.01547634602}},
        {"rhchuck", {0.3140000105, -0.7319999933, 0.01499999966}, {0.3140000105, -0.7278999686, 0.01499999966}},
        {"rhchuck", {-1.125, 0, 0.6999999881}, {-1.125, 0.00410000002, 0.6999999881}},
        {"rhdominique", {0, 0.9449999332, 0.09999999404}, {0, 0.9449999332, -0.2125244141}},
        {"rhdominique", {0, -0.9449999332, 0.09999999404}, {0, -0.9449999332, -0.2125244141}},
        {"rhdominique", {-1.5, 0, 0.5}, {-1.5, 0, 0.0625}},
        {"rhfowlmouth", {0, 0.6375000477, -0.1124999523}, {-0.1000000015, 0.6375000477, -0.1124999523}},
        {"rhfowlmouth", {0, -0.6375000477, -0.1124999523}, {-0.1000000015, -0.6375000477, -0.1124999523}},
        {"rhfowlmouth", {-1.325000048, 0, 0.5500000119}, {-1.425000072, 0, 0.5499999523}},
        {"rhkungpow", {0, 1.706249952, 0.01249998808}, {0, 1.706249952, -0.5761500597}},
        {"rhkungpow", {0, -1.706249952, 0.01249998808}, {0, -1.706249952, -0.5761500597}},
        {"rhkungpow", {-1.5, 0, 0.6999999881}, {-1.5, 0, 0.1113500074}},
        {"rhrodzilla", {-1.649999976, 0, 0}, {-1.649999857, 0, 0}},
        {"rhshtumpy", {0, 0.9974999428, 0.2329999804}, {0, 0.9975000024, 0.1705000103}},
        {"rhshtumpy", {0, -0.9974999428, 0.2329999804}, {0, -0.9975000024, 0.1705000103}},
        {"rhshtumpy", {-1, 0, 0.6000000238}, {-1, 0, 0.5375000238}},
        {"rhskully", {0, 1.034999967, 0.07499998808}, {0, 0.9056249857, -0.1531250179}},
        {"rhskully", {0, -1.034999967, 0.07499998808}, {0, -0.9056249857, -0.1531250179}},
        {"rhskully", {-1.5, 0, 0.8999999762}, {-1.3125, 0, 0.5687499642}},
        {"rhwackula", {-0.5, 1.200000048, 0}, {0, 1.200000048, -0.25}},
        {"rhwackula", {-0.5, -1.200000048, 0}, {0, -1.200000048, -0.25}},
        {"rhwackula", {-2.125, 0, 0.400000006}, {-1.625, 0, 0.1499999762}},
        // Places 0, 3 and 7. Those of the other cars lie as far from the later ones as their pictures (Pack::moved); the last two are the PS2's own
        {"rhskully", {0, 0, -0.212499976}, {0, 0, -0.404687464}},
        {"rhskully", {-0.800000012, 0, 1.25}, {-0.699999988, 0, 0.875}},
        {"rhskully", {2.29999995, 0.0340000018, 0}, {2.01250005, 0.0297500007, -0.21875}},
        {"rhskully", {-0.293249995, 0.804999948, -0.413750023}, {-0.256593734, 0.704374969, -0.580781281}},
        {"rhbt", {-0.375, 0, 1}, {-0.170049995, -0.00600000005, 1.24800003}},
        {"rhshtumpy", {-0.231000006, 0.400000006, 0.574999988}, {-0.137207031, 0.400000006, 0.356201172}},
        {"rhshtumpy", {1.46999991, 0, -0.155499995}, {1.5324707, 0, -0.0929999948}},
        {"rhdominique", {-0.375, 0.324999988, 0.324999988}, {-0.3125, 0.418701172, 0.0124511719}},
        {"rhdominique", {-0.229499996, 0.629999995, -0.0575000122}, {-0.229499996, 0.629999995, -0.244995117}},
        {"jhbtbruno", {2, 0, 0.148000002}, {2.28620005, -0.00600000005, 0.148000121}},
        {"jhbrain", {2.25, 0, 0}, {2.6875, -0.0280000009, -0.0689999983}},
    };
    for (const auto& change : changes)
        if (sameText(name, change.car) && squared(position - change.original) == 0) return change.hd;
    return position;
}

// Where the driver of a car sits that comes from an edition with the other rules. The arenas of Xbox USA have one place for each, those of PS2 Europe and
// HD Europe another. In the other cars he moves with the picture (Pack::moved)
std::optional<V3> seatOf(const pita::Pack& car, const pita::Pack& driver) {
    if (!car.original && !car.later) return {};
    struct Seat {
        std::string_view xbox, car, driver;
        V3 original, later;
    };
    static constexpr Seat seats[] = {
        {"rhskully", "jhviolet", "dwskullyanim0", {-0.8125, 0, 1.25}, {-0.71875, 0, 0.875}},
        {"rhbt", "jhbtbruno", "dwbrunoanim", {-0.375, 0, 1}, {-0.15625, 0, 1.24800003}},
        {"rhshtumpy", "jhsinder", "dwsinderanim1", {-0.21875, 0.40625, 0.5625}, {-0.125, 0.40625, 0.356201172}},
        {"rhdominique", "jhdominique", "dwdominiqueanim1", {-0.375, 0.3125, 0.3125}, {-0.3125, 0.40625, 0.0124511719}},
        {"rhfowlmouth", "jhfowlmouth", "dwfowlmouthanim", {-0.25, 0.21875, 0.46875}, {-0.34375, 0.21875, 0.480000019}},
        {"rhchuck", "jhwhackangus", "dwangusanim", {0.09375, 0, 1}, {0.09375, 0, 1}},
    };
    for (const auto& seat : seats)
        if (sameText(car.name, car.later ? seat.xbox : seat.car) && sameText(driver.name, seat.driver)) return car.later ? seat.later : seat.original;
    return {};
}

// The later cars have a second place 11 beside the middle one, for the vacuum's tube alone (hold 4). PS2 Europe and HD Europe are the same.
std::optional<V3> overdriveTube(std::string_view name) {
    struct Tube {
        std::string_view car;
        V3 at;
    };
    static constexpr Tube tubes[] = {
        {"rhskully", {-1.60125005, 0.568749964, 0.526749969}},
        {"rhbt", {-1.13880002, -0.606000006, 0.947999835}},
        {"rhshtumpy", {-1.39900005, -0.773999989, 0.683499992}},
        {"rhdominique", {-0.540000021, -0.675000012, 0.125}},
        {"rhfowlmouth", {-1.22300005, -0.531000018, 0.500999928}},
        {"rhkungpow", {-0.5, 0, 0.505349934}},
        {"rhchuck", {-1.10000002, -0.695899963, 0.463}},
        {"rhrodzilla", {-1.58838224, -0.96428299, -0.00131356716}},
        {"rhwackula", {-0.100000024, -0.75, 0.430000067}},
        {"rhbrain", {-1.71249998, -0.449999988, 0.119000003}},
    };
    for (const auto& tube : tubes)
        if (sameText(name, tube.car)) return tube.at;
    return {};
}

// Where a car's soft box ends at the back. The Xbox's boxes are longer; these are the later ones, PS2 Europe and HD Europe alike
double overdriveRear(std::string_view name, double rear) {
    struct Rear {
        std::string_view car;
        double at;
    };
    static constexpr Rear rears[] = {
        {"rhskully", -1.313}, {"rhbt", -1.25}, {"rhshtumpy", -0.892}, {"rhdominique", -1.3}, {"rhfowlmouth", -1.44},
        {"rhkungpow", -2}, {"rhchuck", -1.27}, {"rhrodzilla", -1.8}, {"rhwackula", -1}, {"rhbrain", -1.5},
    };
    for (const auto& car : rears)
        if (sameText(name, car.car)) return car.at;
    return rear;
}

// The two side guns in DS2 have a hinge on Xbox. In HD and PS2 the
// targeting frame turns about two axes, with the roll moved to the barrels.
static void gunshipCannon(PackData& body) {
    if (body.frames.size() != 3) return;
    auto& pivot = body.frames[1];
    auto& barrels = body.frames[2];
    const bool left = sameText(body.name, "jhGunshipCannonLeft");
    if ((!left && !sameText(body.name, "jhGunshipCannonRight")) || pivot.joint != physics::JointKind::Hinge ||
        pivot.rest.position.y != (left ? 0.8125f : -0.8125f) || pivot.rest.turn.x != 0.70710677f ||
        barrels.joint != physics::JointKind::Hinge || barrels.parent != 1) return;
    body.frames.front().flags |= physics::FrameData::kNoEnds;
    pivot.joint = physics::JointKind::Universal;
    pivot.flags |= physics::FrameData::kNoEnds;
    pivot.rest.turn = {};
    pivot.damping = 0;
    pivot.gain = 10;
    pivot.ends[0] = {-3.14f, 3.14f};
    pivot.ends[1] = {left ? -0.25f : -0.5f, left ? 0.5f : 0.25f};
    pivot.ends[2] = {-1.57f, 1.57f};
    barrels.rest.position.y = -barrels.rest.position.z;
    barrels.rest.position.z = left ? 4.470348358e-08f : 0;
    barrels.rest.turn = {0.5, 0.5, 0.5, 0.5};
}

// JG2 keeps the same slide and 37 bending boards on both discs.
// The frame permits the sink controller to bend it only on Xbox.
// Match the slide limits and response together with the trigger in crossing().
static void sinkingBridge(PackData& body, bool later) {
    if (body.frames.size() != 1 || body.shapes.size() != (later ? 38u : 37u)) return;
    auto& deck = body.frames.front();
    if (deck.joint != physics::JointKind::Slide || deck.flags != (later ? 242 : 154)) return;
    deck.flags = later ? 154 : 242;
    const float limit = later ? 0.1f : 3.14159274f;
    deck.ends[2] = {-limit, limit};
}

// TR3 has a driven ramp in the original and a heavier, unpowered
// hinge under Overdrive. The mesh and the pivot position are common.
static void cartPivot(PackData& body, bool later) {
    if (body.frames.size() != 2 || body.frames.back().joint != physics::JointKind::Hinge) return;
    body.startsAsleep = later;
    auto& hinge = body.frames.back();
    hinge.signal = later ? 0 : 1;
    hinge.mass = later ? 1024 : 128;
    hinge.inverseMass = 1.0 / hinge.mass;
    const double moment = later ? 2837.79199f : 88.6809998f;
    hinge.inertia = {moment, moment, moment};
    hinge.damping = later ? moment * 0.5 : 0;
    hinge.ends[2] = later ? std::array<physics::f32, 2>{-0.25, 0.5} : body.frames.front().ends[2];
}

// The original has a separate flexible deck on the pivot. The
// later hinge carries the planks itself, along its local x axis.
static void drawbridge(PackData& body, bool later) {
    if (body.frames.size() != (later ? 3u : 2u) || body.shapes.size() != 5) return;
    auto& hinge = body.frames[1];
    if (hinge.joint != physics::JointKind::Hinge || hinge.signal != 1) return;
    hinge.spring = later ? 9 : 50;
    hinge.gain = later ? 21 : 25;
    hinge.flags = later ? 154 : 2 | physics::kMayBend;
    if (later) body.frames.back().flags &= ~physics::kMayBend;
}

static void portcullis(PackData& body, bool later) {
    if (body.frames.size() != 2 || body.shapes.size() != 1) return;
    auto& slide = body.frames.back();
    if (slide.signal != 1 || slide.mass != 512) return;
    slide.flags = later ? 26 : 18;
    slide.spring = later ? 8 : 4;
    slide.gain = later ? 6 : 11;
}

static void originalBody(PackData& body);
static void matchOverdriveSource(PackData& body) {
    if (sameText(body.name, "dwJG1RopeBridge0")) return deckContacts(body);
    if (!body.source) return;
    if (body.source->layout == pita::Layout::HD) return cutCorners(body);
    if (body.kind == physics::PackKind::Car) {
        for (const auto& c : kCars) matchCar(body, c, true);
        return;
    }
    if (body.source->layout == pita::Layout::Xbox) {
        if (body.source->later) return originalBody(body);  // here the later one's
        if (sameText(body.name, "jhJG2SinkingBridge1")) return sinkingBridge(body, true);
        if (sameText(body.name, "jhTR3TeeteringHayCart")) return cartPivot(body, true);
        if (sameText(body.name, "jhPortcullis")) return portcullis(body, true);
        if (sameText(body.name, "jhTR3SmashingDrawbridge1")) return drawbridge(body, true);
        gunshipCannon(body);
        return projectile(body);
    }
    if (body.source->layout != pita::Layout::Overdrive) return;
    adjustFrames(body);
    if (body.shapes.empty()) return;
    // DS2 only. The space sheep already have the longer line in both
    // editions. Keep the separate point below the body for the feet.
    if (sameText(body.name, "dwSheep") && shapeSum(body) == 0x390d32f946aed1c3ULL) {
        auto& shape = body.shapes.front();
        shape.kind = physics::ShapeKind::Line;
        shape.radius = 0.75;
        shape.flags = physics::Shape::kManyPoints;
        shape.points = {{0, 0, 0.25}, {0.25, 0, -1.09278471e-08}};
        return;
    }
    singleShape(body);
}

// The box that a car's body bends in. How far it leans and where its weapons sit then goes by it, so a match has one for all discs.
// As the files of Xbox USA and HD Europe have it; PS2 and HD differ for Bruno alone. A replacement keeps its own.
static void bendBox(PackData& body, bool overdrive) {
    using Box = std::array<V3, 2>;  // middle, half
    struct Change {
        std::string_view original, later;
        Box xbox, hd;
    };
    static constexpr Change changes[] = {
        {"rhskully", "jhviolet", {{{-0.3f, 0, 0}, {1.8f, 0.88f, 1}}}, {{{}, {1.313f, 0.875f, 1.2f}}}},
        {"rhbt", "jhbtbruno", {{{0.4f, 0, -0.15f}, {2, 0.63f, 0.9f}}}, {{{0, 0, 0.4f}, {1.25f, 1, 1.2f}}}},
        {"rhshtumpy", "jhsinder", {{{}, {1.25f, 1, 0.75f}}}, {{{}, {0.892f, 1, 0.824f}}}},
        {"rhdominique", "jhdominique", {{{-0.325f, 0, 0.175f}, {1.87f, 0.95f, 0.75f}}}, {{{-0.05f, 0, 0}, {1.25f, 0.95f, 0.93f}}}},
        {"rhfowlmouth", "jhfowlmouth", {{{-0.13f, 0, -0.125f}, {1.9f, 0.65f, 0.7f}}}, {{{}, {1.44f, 0.5f, 1}}}},
        {"rhkungpow", "jhflemming", {{{0, 0, 0.1f}, {1.75f, 1, 0.5f}}}, {{{}, {2, 1.25f, 1.625f}}}},
        {"rhchuck", "jhwhackangus", {{{0.12f, 0, 0.15f}, {2, 0.9f, 1.2f}}}, {{{0, 0, 0.15f}, {1.27f, 0.9f, 1.2f}}}},
        {"rhrodzilla", "jhtwrecks", {{{-0.4f, 0, -0.1f}, {1.625f, 0.95f, 0.875f}}}, {{{-0.5f, 0, -0.1f}, {1.3f, 0.95f, 1.25f}}}},
        {"rhwackula", "jhcountearl", {{{-0.85f, 0, 0.25f}, {2.2f, 1.1f, 0.75f}}}, {{{0.45f, 0, 0.15f}, {1.45f, 1.2f, 0.9f}}}},
        {"rhbrain", "jhbrain", {{{0.625f, 0, -0.25f}, {1.875f, 1.25f, 0.75f}}}, {{{}, {1.5f, 1.25f, 1}}}},
    };
    static constexpr Box ps2Bruno{{{}, {1.25f, 1, 0.8f}}};
    if (!body.source || body.frames.empty()) return;
    const bool xbox = body.source->layout == pita::Layout::Xbox;
    for (const auto& c : changes) {
        if (!sameText(body.name, xbox ? c.original : c.later)) continue;
        const auto has = physics::SoftShape::of(*body.source, body.source->frames.front());
        const V3 moved(body.source->later ? body.source->moved : Vec3{});  // pita::makeLater
        const auto same = [&](const Box& box) { return physics::squared(has.centre - moved - box[0]) < kSame && physics::squared(has.half - box[1]) == 0; };
        if (same(xbox ? c.xbox : c.hd) || (body.source->layout == pita::Layout::Overdrive && c.later == "jhbtbruno" && same(ps2Bruno)))
            body.frames.front().bends = overdrive ? c.hd : c.xbox;
        return;
    }
}

void overdriveBody(PackData& body) {
    if (body.kind == physics::PackKind::Car) bendBox(body, true);
    body.laterSums = true;
    matchNumbers(body, true);
    matchOverdriveSource(body);
    // Frame load, PS2 0x17ad70 and HD 0x235428. Keep lighter and inverted gravity.
    for (auto& frame : body.frames)
        if (frame.gravity > 1) frame.gravity = 1;
}

std::vector<physics::Shape> xboxCutShapes(const pita::Pack& pack) {
    if (pack.layout == pita::Layout::Xbox || pack.packObject().byte(0x3d) != static_cast<uint8_t>(physics::PackKind::Car)) return {};
    auto body = physics::packData(pack);
    for (const auto& car : kCars)
        if (matchCar(body, car, false)) return std::move(body.shapes);
    return {};
}

// The Xbox's masses and contacts of weapons and what they fire, from pita/original_packs.inc
static void originalBody(PackData& body) {
    for (const auto& own : body.source->otherFrames) {
        auto& frame = body.frames.at(own.frame);
        const auto& n = own.numbers;
        frame.mass = n[0], frame.inverseMass = 1.0 / frame.mass, frame.inertia = {n[1], n[2], n[3]};
        frame.gravity = n[4], frame.damping = n[5], frame.spring = n[6], frame.gain = n[7];
    }
    for (const auto& own : body.source->otherJoints) {
        auto& frame = body.frames.at(own.frame);
        frame.joint = static_cast<physics::JointKind>(own.kind[0]);
        frame.flags = own.kind[1], frame.flags2 = own.kind[2], frame.follows = own.kind[3], frame.signal = own.kind[4];
    }
    if (body.source->otherShapes.empty() && !body.source->noShapes) return;
    body.shapes.clear();
    for (auto& frame : body.frames) frame.shapes.clear();
    for (const auto& own : body.source->otherShapes) {
        body.frames.at(own.frame).shapes.push_back(static_cast<uint32_t>(body.shapes.size()));
        auto& shape = body.shapes.emplace_back();
        shape.source = &body.source->objects.at(own.object);
        shape.kind = static_cast<physics::ShapeKind>(own.kind[0]);
        shape.material = own.kind[1], shape.priority = own.kind[2], shape.type = own.kind[3], shape.flags = own.kind[4];
        shape.radius = own.numbers.at(0), shape.lineRadius = own.numbers.at(1);
        for (size_t i = 2; i + 3 <= own.numbers.size(); i += 3) shape.points.emplace_back(own.numbers[i], own.numbers[i + 1], own.numbers[i + 2]);
        shape.messages = own.messages;
    }
}

// The later cars' doors, lids and exhausts hang in joints that the Xbox's cars do not have: there they are one with the car.
// Held as the later versions hold a whole panel (HD 0x230778), with the way from the hinge to its middle
static void closePanels(PackData& car) {
    static constexpr std::string_view kPanels[] = {
        "leftpipe", "rightpipe",                                                    // BT
        "door left", "door right", "trunk lid",                                     // Dominique
        "door front left", "door front right", "door rear left", "door rear right", "trunk lid left", "trunk lid right",  // Fowlmouth
        "left door dof", "right door dof",                                          // Sinder
        "ldoor", "rdoor", "tailgate",                                               // T. Wrecks
        "exhaust dof", "side hatch dof left", "side hatch dof right",               // Violet
        "hay Lslider", "hay Rslider",                                               // Whack Angus
    };
    for (auto& frame : car.frames) {
        if (std::none_of(std::begin(kPanels), std::end(kPanels), [&](std::string_view name) { return sameText(frame.name, name); })) continue;
        frame.joint = physics::JointKind::Rigid;
        frame.rest.position += rotate(frame.rest.turn, frame.jointOffset);
        frame.jointOffset = {};
    }
}

void xboxBody(PackData& body) {
    if (body.kind == physics::PackKind::Car) bendBox(body, false);
    matchNumbers(body, false);
    if (body.source) originalBody(body);
    if (sameText(body.name, "dwPortcullis")) return portcullis(body, false);
    if (sameText(body.name, "dwTR3SmashingDrawbridge1")) return drawbridge(body, false);
    if (sameText(body.name, "dwTR3TeeteringHayCart")) return cartPivot(body, false);
    if (sameText(body.name, "dwJG2SinkingBridge1")) return sinkingBridge(body, false);
    if (sameText(body.name, "dwJG1RopeBridge3")) return plankJoints(body);
    if (!body.source || body.source->layout == pita::Layout::Xbox || body.kind != physics::PackKind::Car) return;
    for (const auto& c : kCars) matchCar(body, c, false);
    closePanels(body);
}

}  // namespace rerun::world
