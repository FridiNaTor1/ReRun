#include "world/match_layout.h"

#include <algorithm>
#include <span>

#include "data/disc.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/scenery_hull.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::Shape;
using physics::V3;
using Corner = SceneryHull::Corner;

#include "world/rocket_contacts.inc"

const SceneryHull kSolid(50), kLaterRocketHull(50, 0.5);
const SceneryHull kLeftWheel(210, 0.125, 4), kRightWheel(210, 0.125, 5);

// The later raceway combines the post, wheel and cap of each side
// into one convex piece. The two turning frames also trade places.
// Signal 1 is always the left wheel.
void wheels(Pack& pack, bool later) {
    auto& space = *pack.world.space;
    const auto& shapes = pack.body->body->shapes;
    auto middle = shapes.at(0);
    for (auto& point : middle.points) {
        if (point.x < 0) point.x = later ? -4 : -2;
        point.z = point.z > 1 ? (later ? 3.0 : 2.25) : (later ? 0.0 : 0.75);
    }
    space.reshape(*pack.root().body, {middle});
    for (size_t i : {1, 2}) {
        auto& frame = *pack.frames.at(i)->body;
        const bool left = frame.body->signal == 1;
        const auto& mesh = *pack.shared->data.mesh;
        if (later) {
            space.reshape(frame, {left ? kSolid.make(mesh, kLaterLeft) : kSolid.make(mesh, kLaterRight)});
        } else {
            auto wheel = (left ? kLeftWheel : kRightWheel).make(mesh, kTyre);
            auto cap = left ? kSolid.make(mesh, kLeftCap) : kSolid.make(mesh, kRightCap);
            space.reshape(frame, {kSolid.make(mesh, kPost), wheel, cap});
        }
    }
}

// The later rocket combines the six windows with its body. Both
// editions keep the same mesh, including the corners at the seams.
void rocket(Pack& pack, bool later) {
    const auto& hull = later ? kLaterRocketHull : kSolid;
    using Pieces = std::span<const std::span<const Corner>>;
    const auto pieces = later ? Pieces(kLaterRocket) : Pieces(kOriginalRocket);
    std::vector<Shape> shapes;
    for (auto corners : pieces) shapes.push_back(hull.make(*pack.shared->data.mesh, corners));
    pack.world.space->reshape(*pack.root().body, std::move(shapes));
}

// Each stationary target has a level message that opens the blast
// door. Copy the message beside its sender, then bind the local door.
Ref<Pack> targetWithDoor(World& world, const pita::Level& file) {
    const auto it = std::ranges::find_if(file.instances, [](const auto& i) { return sameText(i.pack->name, "jhSPTargetAnim"); });
    if (it == file.instances.end()) throw FormatError("missing island target");
    pita::Level one;
    one.instances.push_back(*it);
    one.instances.front().firstObject = 0;
    const auto count = 1 + 2 * it->pack->frames.size() + it->pack->functions.size();
    auto command = pita::kNothing;
    for (size_t i = 0; i < count; ++i) {
        auto& object = one.objects.emplace_back(file.objects.at(it->firstObject + i));
        object.instance = 0;
        for (auto& value : object.values) {
            if (value.name != "l0_collision_messages") continue;
            auto& list = std::get<pita::References>(value.data);
            if (list.size() != 1 || command != pita::kNothing) throw FormatError("unexpected target command");
            command = list.front();
            list.front() = static_cast<uint32_t>(count);
        }
    }
    auto& message = one.objects.emplace_back(file.objects.at(command));
    for (auto& value : message.values)
        if (value.offset == 8) std::get<pita::Reference>(value.data).index = pita::kNothing;
    std::vector<Ref<Pack>> made;
    const auto objects = world.make(one, made);
    auto* open = as<Message>(objects.at(count).get());
    Func* door = nullptr;
    for (const auto& p : world.level->packs)
        if (sameText(p->shared->name(), "cfSP2BlastDoor")) door = p->find("jh_TriggeredDoor", false);
    if (!open || !door) throw FormatError("missing target door");
    open->target = door;
    return made.at(0);
}

void targets(World& world, const pita::Level& file, bool later) {
    const auto mode = world.setup.mode;
    if (mode == pita::GameMode::Race) return;
    auto& roots = world.level->packs;
    if ((mode == pita::GameMode::Flags) == later) {
        auto target = targetWithDoor(world, file);
        if (!later)
            target->setPlace({V3{6565, -280, 427} * 0.03125, physics::Q4(pita::arenaTurn(0x39e00000u, later))}, false);
        roots.push_back(target);
    } else {
        std::erase_if(roots, [&](const Ref<Pack>& p) {
            return sameText(p->shared->name(), "jhSPTargetAnim") && (!later || p->body->place.position.x > 200);
        });
    }
}

}  // namespace

void rocketScenery(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    if (xbox == later) targets(world, file, later);
    constexpr SceneryTurn turns[] = {
        {509, 4582, 783, 1, 0x806123fbu, 0x80811ffbu},
        {4394, -870, 461, 3, 0x39c09010u, 0x39a0900fu},
        {-2592, -2102, 2047, 2, 0xd4678d93u, 0xd4678d92u},
        {669, 970, 464, 3, 0xa57de7bau, 0xa57de7bau},
        {1718, -1590, 576, 2, 0x7a5f4c70u, 0x7a5f4c70u},
        {-2154, -323, 552, 2, 0xfcfc8bfdu, 0xfcfc8ffeu},
        {-803, -3450, 661, 5, 0x587d8c4eu, 0x585d904eu},
    };
    for (auto& p : world.level->packs) {
        const auto name = lowerText(p->shared->name());
        if (name == "cfsp2blastdoor" && ps2) {
            // Only PS2 shrinks the moving panel.
            const auto& shapes = p->body->body->shapes;
            auto panel = shapes.at(1);
            panel.points.clear();
            constexpr uint16_t vertices[] = {60, 61, 159, 163, 162, 68, 66, 169, 229, 160, 225, 165};
            for (auto i : vertices) panel.points.push_back(SceneryHull::point(*p->shared->data.mesh, {i, 0, 0, 0}));
            panel.radius = 0.25;
            world.space->reshape(*p->frames.at(1)->body, {panel, shapes.at(2)});
        }
        if (xbox != later) continue;
        if (name == "dpspeedwheels" || name == "cfsp2krocket0" || name == "jhsptargetanim" || name == "dwsp2kcrystalforestd")
            matchTurns(*p, turns, later);
        if (name == "dpspeedwheels") wheels(*p, later);
        if (name == "cfsp2krocket0") rocket(*p, later);
    }
}

}  // namespace rerun::world
