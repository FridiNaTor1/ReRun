#include "world/match_layout.h"

#include <algorithm>
#include <cmath>

#include "data/disc.h"
#include "funcs/liquid.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/scenery_hull.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

const SceneryHull kHull(255);

// The later course thins out the graveyard and moves the ramps.
// Separate the two sets of exceptions to the common placements.
struct Prop {
    std::string_view name;
    GridPose pose;
};

constexpr Prop kOld[] = {
    {"cftr2fcrypta0", {-2880, -3113, 26, 0x0000cc15u}},
    {"cftr2fcrypta0", {-954, -2024, 29, 0x11e02800u}},
    {"cftr2fcrypta0", {1681, -114, -183, 0x135fac0fu}},
    {"cftr2fcrypta0", {1379, -59, -180, 0x7f9e8c00u}},
    {"cftr2fgravestonea", {-2956, -2695, 66, 0xbd8057e6u}},
    {"cftr2fgravestonea", {-3315, -2851, 112, 0xce00cff1u}},
    {"cftr2fgravestonea", {-3023, -2932, 77, 0xbea0cff6u}},
    {"cftr2fgravestonea", {-3351, -3074, 107, 0xc901200au}},
    {"cftr2fgravestonea", {4925, -3782, 335, 0x867fd829u}},
    {"cftr2fgravestonea", {5069, -3695, 366, 0x8cdfb024u}},
    {"cftr2fgravestonea", {4526, -3480, 285, 0x8abf841au}},
    {"cftr2fgravestonea", {4712, -3785, 310, 0x869fd81fu}},
    {"cftr2fgravestonea", {6509, -2937, 442, 0x7cffac00u}},
    {"cftr2fgravestonea", {6501, -2425, 458, 0x79bfb3f1u}},
    {"cftr2fgravestonea", {1447, -1007, -91, 0xee3fd805u}},
    {"cftr2fgravestonea", {1616, -1236, -104, 0x03ffd824u}},
    {"cftr2fgravestonea", {-1177, 1820, -106, 0xb85fac00u}},
    {"cftr2fgravestonea", {-1133, 1862, -113, 0xa01fd805u}},
    {"cftr2fgravestonea", {-1296, 1628, -114, 0xb320a40fu}},
    {"cftr2fgravestonea", {-826, -362, -148, 0x8180a7fbu}},
    {"cftr2fgravestonea", {-579, -499, -157, 0x8160a7fbu}},
    {"cftr2fgravestoneb", {-2916, -2936, 65, 0xbea0cff6u}},
    {"cftr2fgravestoneb", {4865, -3728, 330, 0x82800029u}},
    {"cftr2fgravestoneb", {6249, -2705, 438, 0x6ddfdbf6u}},
    {"cftr2fgravestoneb", {-5241, -460, 459, 0x839fb3fbu}},
    {"cftr2fgravestoneb", {-5179, -778, 468, 0x80207ff6u}},
    {"cftr2fgravestoneb", {-5365, -890, 478, 0x81c0a7fbu}},
    {"cftr2fgravestoneb", {1524, -827, -96, 0xea7f87e6u}},
    {"cftr2fgravestoneb", {-1235, 1801, -107, 0xb21fb000u}},
    {"cftr2fgravestoneb", {-5516, -1063, 478, 0x839fb3fbu}},
    {"cftr2fgravestoneb", {-650, -384, -144, 0x8040cff6u}},
    {"cftr2fgravestonec", {-3143, -2791, 89, 0xc660a7ecu}},
    {"cftr2fgravestonec", {-5403, -549, 475, 0x811fd800u}},
    {"cftr2fgravestonec", {-996, 1809, -105, 0xb080540au}},
    {"cftr2fgravestoned", {-3244, -2903, 105, 0xc680cff6u}},
    {"cftr2fgravestoned", {-3426, -2977, 123, 0xbd80f7fbu}},
    {"cftr2fgravestoned", {4666, -3673, 305, 0x8e7f841fu}},
    {"cftr2fgravestoned", {6691, -2464, 468, 0x74bf87fbu}},
    {"cftr2fgravestoned", {6127, -2787, 432, 0x7ae003f6u}},
    {"cftr2fgravestoned", {6332, -2539, 444, 0x7bffdbf1u}},
    {"cftr2fgravestoned", {-5338, -412, 457, 0x819f87fbu}},
    {"cftr2fgravestoned", {-5274, -573, 470, 0x838003fbu}},
    {"cftr2fgravestoned", {-5247, -927, 470, 0x8560fbfbu}},
    {"cftr2fgravestoned", {-5350, -664, 478, 0x86a00000u}},
    {"cftr2fgravestoned", {1641, -787, -95, 0x07dfafdcu}},
    {"cftr2fgravestoned", {1638, -999, -84, 0x0e1fb005u}},
    {"cftr2fgravestoned", {1494, -1245, -107, 0xfae00024u}},
    {"cftr2fgravestoned", {-1392, 1587, -115, 0xb200500au}},
    {"cftr2fgravestoned", {-1059, 1651, -120, 0xb9a1201au}},
    {"cftr2fgravestoned", {-5511, -952, 482, 0x838003fbu}},
    {"cftr2fgravestoned", {-739, -509, -155, 0x8460a7fbu}},
    {"cftr2fgravestonerampa0", {-4951, -662, 420, 0x83e0f7e6u}},
    {"cftr2fgravestonerampa0", {-602, 1882, -132, 0xc080880au}},
    {"cftr2fgravestonerampb0", {1938, 217, -37, 0xd5c0a471u}},
    {"cftr2kstatueb", {3259, 2135, 36, 0x80400000u}},
    {"cftr2kstatuebase0", {3259, 2136, -1, 0x5ae00000u}},
    {"cftrfrockpilea", {-1448, 1865, -151, 0x897e8ffbu}},
    {"cftrfrockpilea", {1510, -112, -186, 0x83a0a40au}},
    {"dwtr1kscarytreea", {-1476, 1919, -163, 0x4a40a7d2u}},
    {"dwtr1kscarytreea", {1504, -120, -187, 0xd0a02815u}},
};

constexpr Prop kNew[] = {
    {"cftr2fcrypta0", {720, -1114, -124, 0x133fb00fu}},
    {"cftr2fgravestonerampa0", {-3767, 303, 150, 0x92c113ecu}},
    {"cftr2fgravestonerampb0", {404, -1198, -105, 0xd5c0a470u}},
    {"cftrfrockpilea", {553, -1030, -128, 0x83a0a00au}},
    {"dwtr1kscarytreea", {501, -1124, -116, 0x7c009ff9u}},
};

constexpr SceneryTurn kTurns[] = {
    {-3872, -1440, 173, 0, 0x13400000u, 0x13200000u},
    {-4032, -608, 203, 0, 0x13400000u, 0x13200000u},
    {-3968, -992, 190, 4, 0x13400000u, 0x13200000u},
    {-3616, -512, 145, 4, 0x81600000u, 0x81800000u},
    {-5519, 1802, 301, 1, 0x9fe02be7u, 0xa0002be7u},
    {1953, -1150, -113, 1, 0x135fac1fu, 0x135fb01eu},
    {5357, -4051, 363, 3, 0x549efffcu, 0x547efffdu},
    {3855, 979, 133, 3, 0x135faffbu, 0x133fb3fbu},
    {-3019, -321, -3, 0, 0x80000000u, 0x80200000u},
    {-2878, -3212, 16, 2, 0x80000000u, 0x80200000u},
    {-1216, -2066, 28, 4, 0x80000000u, 0x80200000u},
    {3564, 1207, 125, 4, 0x4ba02bfbu, 0x4b802bfbu},
    {-5535, -4244, 257, 0, 0xdac07ffbu, 0xdae07bfbu},
    {2676, 4535, 171, 4, 0x691fdbe6u, 0x68ffdbe7u},
    {-2864, -135, -19, 4, 0x77002824u, 0x77002823u},
    {-3576, -3302, 81, 7, 0xa5217000u, 0xa5216c00u},
    {5098, -3942, 316, 7, 0xa53f5c24u, 0xa53f6023u},
    {5544, 2749, 316, 3, 0xccbfd80fu, 0xccdfd80fu},
    {-966, 201, -153, 6, 0x15ffd800u, 0x15dfd800u},
    {-4999, -1880, 314, 7, 0xa660cc00u, 0xa680cc00u},
    {3360, 362, 125, 6, 0x80400000u, 0x80600000u},
    {3259, 2135, 36, 4, 0x80400000u, 0x80600000u},
    {5379, -4954, 293, 0, 0x8de00000u, 0x8e000000u},
    {-5372, -2725, 236, 0, 0xf3400000u, 0xf3600000u},
    {-2442, -3510, -104, 2, 0xf7000000u, 0xf7200000u},
    {-7003, -88, 265, 4, 0x75e00000u, 0x75c00000u},
    {653, 4404, -99, 2, 0xc3e00000u, 0xc4000000u},
    {2215, -3077, -195, 6, 0x80000000u, 0x80200000u},
    {-755, -2382, -39, 5, 0x6cc00000u, 0x6ca00000u},
    {-4045, -3474, 88, 6, 0x6cc00000u, 0x6ca00000u},
    {-3631, 1696, 26, 5, 0x98600000u, 0x98800000u},
    {5665, 3681, 286, 3, 0x8a200000u, 0x8a400000u},
    {-5643, -1686, 330, 3, 0x17000000u, 0x16e00000u},
    {3811, -3088, 162, 7, 0x45200000u, 0x45000000u},
    {-5903, 897, 365, 7, 0xe9000000u, 0xe9200000u},
    {3040, 4680, 195, 0, 0xee1f37f1u, 0xee3f37f1u},
    {-3228, -3133, 62, 0, 0x7e5f5c1fu, 0x7e3f5c1eu},
    {4181, -3452, 236, 4, 0x74e0a7f1u, 0x74c0a3f1u},
    {-5903, 40, 402, 4, 0x50a057fbu, 0x50a053fbu},
    {-2748, -2750, 23, 3, 0xb8407ff1u, 0xb8607bf1u},
    {-5482, 1929, 292, 6, 0x4280cc00u, 0x4260cc00u},
    {-3332, -116, 52, 5, 0x0001200au, 0x00011c0au},
    {5274, -3891, 350, 3, 0x793f5fe6u, 0x793f5fe7u},
};

// The 47 water contacts follow the corners of the installed surface.
// Vertical offsets also give the submerged face of each piece.
struct Corner { uint16_t vertex; int16_t x, y, z; };

#include "world/graveyard_water.inc"

#include "world/graveyard_wall.inc"

V3 corner(const Pack& pack, const Corner& c) {
    const auto& v = pack.shared->data.mesh->vertices.at(c.vertex).position;
    return {(std::round(v[0] * 32.0) + c.x) / 32, (std::round(v[1] * 32.0) + c.y) / 32,
            (std::round(v[2] * 32.0) + c.z) / 32};
}

// PS2 combines four parts of the gate and omits four wall sections.
// The other contacts survive, with a different order at the end.
void restore(Pack& pack, bool gate) {
    const auto& old = pack.body->body->shapes;
    if (old.size() != (gate ? 5u : 161u)) throw FormatError("unexpected graveyard wall");
    std::vector<physics::Shape> shapes;
    auto add = [&](std::span<const Corner> points) {
        auto& hull = shapes.emplace_back(old[1]);
        hull.points.clear();
        for (const auto& c : points) hull.points.push_back(corner(pack, c));
    };
    if (gate) {
        const std::span<const Corner> points = kGate;
        add(points.first(8));
        shapes.push_back(old[1]);
        shapes.push_back(old[2]);
        add(points.subspan(8, 32));
        add(points.subspan(40, 21));
        add(points.last(21));
        shapes.push_back(old[4]);
        shapes.push_back(old[3]);
    } else {
        const std::span<const Corner> points = kWall;
        shapes.insert(shapes.end(), old.begin(), old.begin() + 71);
        add(points.first(10));
        add(points.subspan(10, 9));
        shapes.insert(shapes.end(), old.begin() + 72, old.begin() + 152);
        add(points.subspan(19, 8));
        add(points.last(8));
        shapes.insert(shapes.end(), old.begin() + 154, old.end());
        for (int i : {153, 152, 71}) shapes.push_back(old[i]);
    }
    pack.world.space->reshape(*pack.root().body, std::move(shapes));
}

void water(Pack& pack) {
    std::vector<V3> points;
    for (const auto& c : kWater) points.push_back(corner(pack, c));
    std::vector<physics::Shape> shapes;
    for (std::span<const uint16_t> row = kPieces; !row.empty();) {
        auto& piece = shapes.emplace_back(kHull.make());
        for (auto i : row.subspan(1, row[0])) piece.points.push_back(points.at(i));
        row = row.subspan(1 + row[0]);
    }
    pack.world.space->reshape(*pack.root().body, std::move(shapes));
    funcs::graveyardLiquid(pack);
}

V3 position(const GridPose& at) { return {at.x / 32.0, at.y / 32.0, at.z / 32.0}; }

}  // namespace

void graveyardScenery(World& world, const pita::Level& file, bool xbox) {
    const bool later = world.setup.rules.overdrive();
    if (!xbox)
        for (auto& p : world.level->packs) {
            if (p->shared->data.layout != pita::Layout::Overdrive) continue;
            if (sameText(p->shared->name(), "cfTR2Gate")) restore(*p, true);
            if (sameText(p->shared->name(), "cfTR2Wall")) restore(*p, false);
        }
    if (xbox != later) return;
    const std::span<const Prop> a = kOld, b = kNew;
    auto& roots = world.level->packs;
    if (later) std::erase_if(roots, [](const auto& p) { return sameText(p->shared->name(), "jhTR2WaterSensor"); });
    // A statue and its base occur twice at the same spot on Xbox.
    // Remove only the first instance of each surplus placement.
    for (const auto& prop : later ? a : b) {
        const auto it = std::ranges::find_if(roots, [&](const auto& p) {
            return sameText(p->shared->name(), prop.name) &&
                   physics::squared(p->body->place.position - position(prop.pose)) <= 3.0 / 1024;
        });
        if (it != roots.end()) roots.erase(it);
    }
    for (auto& p : roots) {
        const auto n = lowerText(p->shared->name());
        if (n == "dptr2khwebhelp6" || n == "dwtr2khwebhelp7") {
            auto pose = p->body->place;
            pose.position.z = (later ? 290 : 291) / 32.0;
            pose.turn = physics::Q4(pita::arenaTurn(later ? 0x807ee400u : 0x805ee400u, later));
            p->setPlace(pose, false);
        }
        if (n == "dwtr2water2") water(*p);
        if (n == "cftr2winnerscircle") {
            auto pose = p->body->place;
            pose.position.z = (later ? 232 : 228) / 32.0;
            p->setPlace(pose, false);
        }
        if (n.starts_with("cftr") || n == "dwtr1kscarytreea") matchTurns(*p, kTurns, later);
    }
    for (const auto& prop : later ? b : a) {
        const auto* data = world.data().pack(prop.name);
        if (!data) throw FormatError("missing graveyard scenery");
        auto p = extraInstance(world, file, *data);
        p->setPlace({position(prop.pose), physics::Q4(pita::arenaTurn(prop.pose.turn, later))}, false);
        roots.push_back(p);
    }
}

}  // namespace rerun::world
