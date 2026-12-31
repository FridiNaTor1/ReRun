#include "world/made_functions.h"
#include "world/match_layout.h"

#include <algorithm>

#include "data/disc.h"
#include "funcs/arena.h"
#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/match_routes.h"
#include "world/world.h"

namespace rerun::world {
namespace {

// A pod has one pointer out of its root, to its camera. Rebase
// that pair together, keeping the camera's internal links intact.
void makePod(World& world, const pita::Level& file, std::string_view camera, int id, int to, bool lap) {
    pita::Level pair;
    const std::string_view pod = lap ? "cfSP1TeleporterShort" : "srSP1TeleporterShort";
    for (const auto name : {camera, pod}) {
        const auto source = std::ranges::find_if(file.instances, [&](const auto& i) { return sameText(i.pack->name, name); });
        if (source == file.instances.end() || source->parent != pita::kNothing) throw FormatError("missing pod or camera");
        const uint32_t first = source->firstObject;
        const auto count = 1 + 2 * source->pack->frames.size() + source->pack->functions.size();
        pair.instances.push_back(*source);
        pair.instances.back().firstObject = static_cast<uint32_t>(pair.objects.size());
        for (size_t i = 0; i < count; ++i) {
            auto obj = file.objects.at(first + i);
            obj.instance = static_cast<uint32_t>(pair.instances.size() - 1);
            for (auto& v : obj.values) {
                if (v.name == "m0_pathPack") v.data = pita::Reference{0};
                else if (v.name == "m0_number") v.data = id;
                else if (v.name == "m0_teleportToNumber") v.data = to;
                else if (obj.instance == 0) {
                    const auto rebase = [first, count](uint32_t& index) {
                        if (index == pita::kNothing) return;
                        if (index < first || index - first >= count) throw FormatError("unexpected camera link");
                        index -= first;
                    };
                    if (auto* r = std::get_if<pita::Reference>(&v.data)) rebase(r->index);
                    if (auto* rs = std::get_if<pita::References>(&v.data))
                        for (auto& r : *rs) rebase(r);
                }
            }
            pair.objects.push_back(std::move(obj));
        }
    }
    auto& roots = world.level->packs;
    const size_t begin = roots.size();
    world.make(pair, roots);
    if (lap) matchPodCamera(*roots.at(begin), id, true, true);
}

// HD hangs the sensor of the wings on the diner's still foot, so the ramp turns away from it. On the PS2 it turns with the ramp
void turnWingSensor(World& world, Pack& diner) {
    Func* wings = diner.find("jh_Pickup", false);
    if (!wings || wings->frame.get() != diner.frames.at(0).get()) return;
    physics::Frame &foot = *diner.body->frames.at(0), &ramp = *diner.body->frames.at(1);
    constexpr int sensor[][3] = {{-1049, 96, -188}, {-988, 96, -210}, {-988, -96, -210}, {-1049, -96, -188},
                                 {-1060, -96, -218}, {-1060, 96, -218}, {-999, 96, -240}, {-999, -96, -240}};
    std::vector<physics::Shape> stay, turn;
    for (const auto index : ramp.body->shapes) turn.push_back(diner.body->body->shapes.at(index));
    for (const auto index : foot.body->shapes) {
        physics::Shape shape = diner.body->body->shapes.at(index);
        if (shape.type != 4) {
            stay.push_back(std::move(shape));
            continue;
        }
        shape.points.clear();
        for (const auto& at : sensor) shape.points.emplace_back(at[0] / 32.0, at[1] / 32.0, at[2] / 32.0);
        turn.push_back(std::move(shape));
    }
    world.space->reshape(foot, std::move(stay));
    world.space->reshape(ramp, std::move(turn));
    wings->frame = diner.frames.at(1).get();
    wings->shared->place.position = pointBack(ramp.pose, physics::point(foot.pose, wings->shared->place.position));
}

void spaceScenery(World& world, const pita::Level& file, bool xbox, bool ps2) {
    auto& roots = world.level->packs;
    const bool later = world.setup.rules.overdrive();
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool extra = later && world.data().arenaContent() == ArenaContent::Later;
    if (race && xbox == later) {
        // The casino moves over the wreck for the lap, and the two
        // original lights do not follow it there.
        if (later)
            std::erase_if(roots, [](const Ref<Pack>& p) {
                const auto& name = p->shared->name();
                return sameText(name, "cfSP1PotLight3") || sameText(name, "cfSP1KCrashedSatellite");
            });
        else
            for (const auto& item : file.instances)
                if (sameText(item.pack->name, "cfSP1PotLight3") || sameText(item.pack->name, "cfSP1KCrashedSatellite"))
                    roots.push_back(copyArenaRoot(world, file, item));
    }
    constexpr SceneryTurn still[] = {
        {-4701, -1085, -976, 4, 0xd647f98eu, 0xd647f58eu},
        {4154, 410, 23, 3, 0x65a02ff9u, 0x65802bf9u},
        {1635, 4246, 875, 4, 0xa89f3be9u, 0xa89f3fe9u},
        {1219, 2762, 883, 6, 0x3cdf3c0du, 0x3cbf3c0du},
    };
    constexpr GridPose before[] = {
        {-875, -2825, 40, 0x5edf3400u}, {1257, -2700, 40, 0xe7c02800u},
        {245, -2967, 40, 0x4900a7f6u}, {2063, -2105, 39, 0xdc200000u},
    };
    constexpr GridPose after[] = {
        {-868, -3068, 39, 0x42f7dd0bu}, {1439, -2890, 38, 0xeef507bcu},
        {311, -3176, 39, 0x35772cc7u}, {2320, -2238, 38, 0xe6d5279bu},
    };
    size_t dish = 0;
    for (auto& p : roots) {
        const auto& name = p->shared->name();
        const auto place = [&](GridPose at) {
            p->setPlace({{at.x / 32.0, at.y / 32.0, at.z / 32.0}, physics::Q4(pita::arenaTurn(at.turn, later))}, false);
        };
        if (!extra && sameText(name, "jhSP1FlosDiner2")) {
            std::erase_if(p->funcs, [](const Ref<Func>& f) { return f->shared->className() == "jh_Pickup"; });
            for (const auto& frame : p->body->frames) {
                std::vector<physics::Shape> shapes;
                for (const auto index : frame->body->shapes) {
                    const auto& shape = p->body->body->shapes.at(index);
                    if (shape.priority != 255 || shape.type != 4) shapes.push_back(shape);
                }
                if (shapes.size() != frame->body->shapes.size()) world.space->reshape(*frame, std::move(shapes));
            }
        }
        if (extra && sameText(name, "jhSP1FlosDiner2")) turnWingSensor(world, *p);
        if (xbox != later && !ps2) continue;
        if (sameText(name, "cfSP1KCasino")) {
            if (race && later) place({3940, 854, -32, 0x80a00000u});
            else if (later) place({1289, 3529, 27, 0x9a000000u});
            else place({1290, 3530, 28, 0x99e00000u});
        } else if (sameText(name, "cfSP1KRadarSmall") && dish < std::size(before)) {
            place(later ? after[dish] : before[dish]);
            if (xbox == later) {
                auto pose = p->body->place;
                constexpr double half = 0.7071067811865476;
                pose.turn = multiply(pose.turn, {half, 0, later ? half : -half, 0});
                p->setPlace(pose, false);
            }
            ++dish;
        } else if (sameText(name, "jhSP1Planet") && xbox == later) {
            auto shapes = p->body->body->shapes;
            for (auto& shape : shapes)
                if (shape.radius == 50) shape.priority = later ? 210 : 50;
            world.space->reshape(*p->root().body, std::move(shapes));
        } else if (sameText(name, "cfSP1KRocket") || sameText(name, "cfSP1KCrashedSatellite") || sameText(name, "cfSP1PotLight3"))
            matchTurns(*p, still, later);
    }
}

void spacePods(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool lap = race && later;
    const auto model = xbox ? "cfSP1TeleporterShort" : "srSP1TeleporterShort";
    const auto camera = [](std::string_view name) {
        if (sameText(name, "jhTeleportPodCameraPath0to1new") || sameText(name, "srTeleportPodCameraPath0to1new")) return 0;
        if (sameText(name, "jhTeleportPodCameraPath1to2new") || sameText(name, "srTeleportPodCameraPath1to2new")) return 1;
        if (sameText(name, "jhTeleportPodCameraPath2to0new")) return 2;
        return -1;
    };
    auto& roots = world.level->packs;
    // The later file leaves the four race camera paths in all modes.
    std::erase_if(roots, [&](const Ref<Pack>& p) {
        const auto& name = p->shared->name();
        if (sameText(name, "srTPPlatformToGateB") || sameText(name, "srTPGateBToPlatform") ||
            sameText(name, "srTPGateAToFlos") || sameText(name, "srTPFlosToGateA")) return !lap;
        return race && xbox == later && (sameText(name, model) || camera(name) >= 0);
    });
    if (race && xbox == later) {
        if (lap) {
            for (int i = 0; i < 4; ++i) makePod(world, file, "jhTeleportPodCameraPath0to1new", i, i ^ 2, true);
        } else {
            makePod(world, file, "srTeleportPodCameraPath0to1new", 0, 1, false);
            makePod(world, file, "srTeleportPodCameraPath1to2new", 1, 2, false);
            makePod(world, file, "jhTeleportPodCameraPath2to0new", 2, 0, false);
        }
    }
    if (xbox == later) {
        // What the pods let out goes along the function's x axis in the later games (m1_forceExitDir, match_numbers.cpp), which they
        // turned for that; the camera's way begins lower
        for (const auto& p : roots) {
            if (!sameText(p->shared->name(), model)) continue;
            for (const auto& f : p->funcs) {
                const auto type = f->shared->className();
                if (type == "jh_TeleportPod") f->shared->place.turn = later ? physics::Q4{0.9470328092575073, 0, 0, -0.32113686203956604} : physics::Q4{};
                else if (type == "jh_PathController") f->shared->place.position.z = later ? 0.0f : 2.63f;
            }
        }
    }
    if (!ps2 && xbox != later) return;
    constexpr GridPose original[] = {
        {-8615, -4772, 119, 0}, {-1182, 2977, 179, 0x56000000u}, {-626, -4412, 177, 0xd4e00000u},
    };
    constexpr GridPose circuit[] = {
        {-8615, -4772, 118, 0}, {-4757, 2665, 302, 0x55e00000u}, {-627, -4412, 177, 0xd5000000u},
    };
    constexpr GridPose pairs[] = {
        {4837, -8537, 256, 0x7e000000u}, {-9599, -6614, 320, 0},
        {-90, -5405, 288, 0x82600000u}, {-4899, -1473, 96, 0x71e00000u},
    };
    for (auto& p : roots) {
        const auto& name = p->shared->name();
        if (sameText(name, model)) {
            const auto target = funcs::targetNumbers(*p);
            if (!target || target->first != 255 || target->second < 0 || target->second >= (lap ? 4 : 3))
                throw FormatError("unexpected pod number");
            const auto& at = (lap ? pairs : later ? circuit : original)[target->second];
            p->setPlace({physics::V3{double(at.x), double(at.y), double(at.z)} * 0.03125, physics::Q4(pita::arenaTurn(at.turn, later))}, false);
        } else if (!lap && camera(name) >= 0) matchPodCamera(*p, camera(name), false, later);
        else if (lap && sameText(name, "srTPPlatformToGateB")) matchPodCamera(*p, 1, true, true);
    }
}

}  // namespace

// The four small radars bend and dance in the later games, in the original they stand still
static void radars(World& world, bool xbox) {
    if (xbox != world.setup.rules.overdrive()) return;
    Ref<SharedFunc> shared;
    for (const auto& pack : world.level->packs) {
        if (!sameText(pack->shared->name(), "cfSP1KRadarsmall")) continue;
        if (!xbox) {
            std::erase_if(pack->funcs, [](const Ref<Func>& f) { return f->shared->className() == "dwTreeContact"; });
            continue;
        }
        if (!shared) {
            shared = functionFor(world, "dwTreeContact", {{"isTree", 0, false}});
            shared->stepList = 2, shared->contactOrder = 3;
        }
        addFunction(*pack, shared);
    }
}

void spaceportScenery(World& world, const pita::Level& file, bool xbox, bool ps2) {
    radars(world, xbox);
    spacePods(world, file, xbox, ps2);
    spaceScenery(world, file, xbox, ps2);
}

}  // namespace rerun::world
