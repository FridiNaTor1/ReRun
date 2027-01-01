#include "world/match_layout.h"
#include "world/made_functions.h"
#include "world/match_bridge.h"
#include "world/match_shelves.h"

#include <algorithm>
#include <cmath>

#include "data/disc.h"
#include "io/text.h"
#include "funcs/match_parts.h"
#include "pita/arena_poses.h"
#include "world/world.h"

namespace rerun::world {

Ref<Pack> copyArenaRoot(World& world, const pita::Level& file, const pita::Instance& item) {
    if (item.parent != pita::kNothing) throw FormatError("expected a root instance");
    const auto& data = *item.pack;
    pita::Level one;
    one.instances.push_back(item);
    one.instances.front().firstObject = 0;
    const size_t count = 1 + 2 * data.frames.size() + data.functions.size();
    for (size_t i = 0; i < count; ++i) {
        const auto& object = file.objects.at(item.firstObject + i);
        if (object.instance != static_cast<size_t>(&item - file.instances.data())) throw FormatError("unexpected instance layout");
        one.objects.push_back(object);
        one.objects.back().instance = 0;
    }
    std::vector<Ref<Pack>> made;
    world.make(one, made);
    return made.at(0);
}

Ref<Pack> extraInstance(World& world, const pita::Level& file, const pita::Pack& data) {
    const auto it = std::ranges::find(file.instances, &world.packForRules(data), &pita::Instance::pack);
    if (it == file.instances.end()) throw FormatError("missing root instance");
    return copyArenaRoot(world, file, *it);
}

namespace {

// The later archives keep these objects in each arena, outside the
// shared weapon batches. Read the selected instances and omission list
// together so the shelf sizes and positions follow the event.
bool laterProp(std::string_view name) {
    if (sameText(name, "mxDS2Dropoff") || sameText(name, "mxSmGateF") || sameText(name, "mxDirArrowL") || sameText(name, "mxDirArrowR")) return true;
    return name.size() == 11 && sameText(name.substr(0, 2), "sr") &&
           (sameText(name.substr(4), "HealthS") || sameText(name.substr(4), "HealthL"));
}

void addProps(World& world, const LevelData& arena) {
    const auto& archive = arena.archives().front();
    const auto it = std::ranges::find_if(archive.files(), [](const PixFile& f) { return sameText(extension(f.name), ".drl"); });
    if (it == archive.files().end()) throw FormatError("missing later arena");
    const auto file = pita::readOverdriveArena(archive.data(*it), arena.packs());
    const auto settings = pita::levelSettings(file);
    const auto& omit = settings.without.at(static_cast<size_t>(world.setup.mode));
    // With both discs installed, take the later flock with its own
    // wander and flee functions. It does not use the Xbox pen path.
    const bool rocket = inArena(world, "SP2");
    const bool launch = inArena(world, "SP3");
    const bool railway = inArena(world, "DS2");
    if (rocket) {
        std::erase_if(world.level->packs, [](const Ref<Pack>& pack) {
            const auto& name = pack->shared->name();
            return sameText(name, "dwSP2Terrain") || sameText(name, "cfSP2SheepAnim") || sameText(name, "jhSP2SheepPath") ||
                   sameText(name, "dwSP2WanderingTargetPath0") || sameText(name, "jhSP2RunningTarget");
        });
    }
    if (railway) {
        std::erase_if(world.level->packs, [](const Ref<Pack>& pack) {
            return sameText(pack->shared->name(), "cfDS2SheepAnim") || sameText(pack->shared->name(), "jhDS2SheepPath0");
        });
    }
    const bool spaceport = inArena(world, "SP1");
    if (spaceport)
        std::erase_if(world.level->packs, [](const Ref<Pack>& pack) { return sameText(pack->shared->name(), "cfSP1FlosDiner2"); });
    for (const auto& item : file.instances) {
        const bool space = spaceport && (sameText(item.pack->name, "jhSP1FlosDiner2") || sameText(item.pack->name, "dwRunTarget"));
        const bool local = (railway && sameText(item.pack->name, "dwSheep")) ||
                          (rocket && (sameText(item.pack->name, "dwSP2Terrain") || sameText(item.pack->name, "dwSheepSpace") ||
                                      sameText(item.pack->name, "dwRunTarget")));
        const bool pad = launch && (sameText(item.pack->name, "dwRunTarget") || sameText(item.pack->name, "mxSP3RaceRampF") ||
                                    sameText(item.pack->name, "mxSP3Plug"));
        if ((!space && !local && !pad && !sameText(item.pack->name, "mxTR3RampExt") && !laterProp(item.pack->name)) || std::ranges::find(omit, item.firstObject) != omit.end()) continue;
        world.level->packs.push_back(copyArenaRoot(world, file, item));
    }
}

constexpr GridPose kJG2Small[] = {
    {-1251, 1861, 59, 0xf2d4d3cbu},
    {624, -1802, 0, 0x0034b000u},
    {4640, -544, 0, 0xbaf8b6ecu},
};

// By the original rules, or in a match that is open to the Xbox disc
bool originalContent(const World& world) { return !world.setup.rules.overdrive() || world.data().arenaContent() == ArenaContent::Xbox; }

void hostProps(World& world, const pita::Level& file, std::span<const GridPose> gates) {
    auto& roots = world.level->packs;
    const bool later = world.setup.rules.overdrive();
    if (later && world.data().arenaContent() == ArenaContent::Later) {
        if (const auto* arena = world.data().laterArena()) addProps(world, *arena);
        return;
    }
    const bool healthTargets = inArena(world, "SP1") || inArena(world, "SP2") ||
                               inArena(world, "SP3");
    std::erase_if(roots, [&](const Ref<Pack>& p) {
        return laterProp(p->shared->name()) || (healthTargets && sameText(p->shared->name(), "dwRunTarget"));
    });
    if (!later || world.setup.mode != pita::GameMode::Race) return;
    const auto it = std::ranges::find_if(roots, [](const Ref<Pack>& p) { return sameText(p->shared->name(), "cfGenericCheckpointGate"); });
    if (it == roots.end()) throw FormatError("race lacks its main gate");
    const auto& model = (*it)->shared->data;
    constexpr double half = 0.7071067811865476;  // quarter turn about y
    for (const auto& gate : gates) {
        auto pack = extraInstance(world, file, model);
        const auto turn = multiply(physics::Q4(pita::arenaTurn(gate.turn, later)), {half, 0, half, 0});
        pack->setPlace({{gate.x / 32.0, gate.y / 32.0, gate.z / 32.0}, turn}, false);
        roots.push_back(pack);
    }
}

// The later post and its wheel are modelled along local x. Only the
// post's root changes basis, its children already carry their own turn.
void goal(World& world, Pack& pack, bool xbox) {
    using physics::ShapeKind;
    auto& root = *pack.root().body;
    auto place = pack.body->place;
    const auto& body = *pack.body->body;
    const physics::V3 offset{-5.0 / 32, -3.0 / 32, 5.0 / 32};  // separate Xbox trigger relative to the post
    if (xbox) {
        if (root.body->shapes.size() != 1) return;
        auto shape = body.shapes.at(root.body->shapes.front());
        if (shape.kind != ShapeKind::Line || shape.radius != 4) return;
        place.position -= offset;
        pack.setPlace(place, false);
        shape.kind = ShapeKind::Point;
        shape.radius = 7;
        shape.priority = 211;
        shape.type = 4;
        shape.flags = 144;
        shape.points = {{}};
        world.space->reshape(root, {shape});
        return;
    }
    if (root.body->shapes.size() != 2) return;
    auto post = body.shapes.at(root.body->shapes.front());
    auto shape = body.shapes.at(root.body->shapes.back());
    if (post.kind != ShapeKind::Hull || shape.kind != ShapeKind::Point || shape.radius != 7) return;
    place.turn = {0.5, -0.5, -0.5, -0.5};
    pack.setPlace(place, false);
    if (world.setup.rules.overdrive()) return;
    shape.kind = ShapeKind::Line;
    shape.radius = 4;
    shape.priority = 255;
    shape.type = 0;
    shape.flags = 132;
    const physics::V3 half{0, 0, 4};
    shape.points = {rotateBack(place.turn, offset + half), rotateBack(place.turn, half)};
    world.space->reshape(root, {post, shape});
}

// The boards are the same. Only Xbox has the separate loading
// volume. Only the later games have a floor under the crossing.
void crossing(World& world, Pack& pack, bool bridge, bool later) {
    auto& root = *pack.root().body;
    const size_t common = bridge ? 37 : 455;
    const bool add = bridge != later;
    if (root.body->shapes.size() != common + (add ? 0 : 1)) return;
    std::vector<physics::Shape> shapes;
    shapes.reserve(common + 1);
    for (size_t i = 0; i < common; ++i)
        shapes.push_back(pack.body->body->shapes.at(root.body->shapes[i]));
    if (add) {
        auto shape = shapes.front();
        if (shape.kind != physics::ShapeKind::Hull || !shape.normals.empty() || !shape.messages.empty() ||
            shape.material != 11 || shape.type != (bridge ? 5 : 0)) return;
        if (bridge) {
            shape.radius = 0.25;
            shape.type = 4;
            shape.priority = 209;
            constexpr double x = 12, y = 3.25, z = 3;
            shape.points = {{-x, y, z}, {x, y, z}, {x, -y, z}, {-x, -y, z},
                            {-x, -y, 0}, {-x, y, 0}, {x, y, 0}, {x, -y, 0}};
        } else {
            shape.radius = 2;
            shape.points = {{79, -64, -5.5}, {31, -64, -5.5}, {31, 96, -5.5}, {79, 96, -5.5}};
        }
        shapes.push_back(std::move(shape));
    }
    world.space->reshape(root, std::move(shapes));
}

// The original race leaves the bush and rock in place and uses
// a second instance of the large gate at the east end.
void race(World& world, const pita::Level& file, bool later) {
    auto& roots = world.level->packs;
    const auto besideGate = [](const Pack& pack) {
        const auto& p = pack.body->place.position;
        const auto& name = pack.shared->name();
        const auto at = [&](double x, double y) { return std::abs(double(p.x) - x) <= 0.03125 && std::abs(double(p.y) - y) <= 0.03125; };
        return (sameText(name, "cfJGFbusha") && at(132.78125, -30.28125)) || (sameText(name, "cfJGFrockA") && at(124, -36.59375));
    };
    if (later)
        std::erase_if(roots, [&](const Ref<Pack>& pack) {
            return besideGate(*pack) || (sameText(pack->shared->name(), "cfGenericCheckpointGate") && pack->body->place.position.x == 145);
        });
    for (const auto& p : roots) {
        if (!sameText(p->shared->name(), "cfGenericCheckpointGate") || p->body->place.position.x != -145) continue;
        auto place = p->body->place;
        place.turn = physics::Q4(pita::arenaTurn(later ? 2791412686u : 2791413710u, later));
        p->setPlace(place, false);
    }
    const auto add = [&](std::string_view name, physics::V3 at, uint32_t turn) {
        const auto it = std::ranges::find_if(roots, [&](const Ref<Pack>& p) { return sameText(p->shared->name(), name); });
        if (it == roots.end()) return;
        auto pack = extraInstance(world, file, (*it)->shared->data);
        pack->setPlace({at, physics::Q4(pita::arenaTurn(turn, later))}, false);
        roots.push_back(pack);
    };
    if (!later) {
        add("cfGenericCheckpointGate", {145, -17, 0}, 1518338048u);
        add("cfJGFbusha", {132.78125, -30.28125, 0}, 2298478592u);
        add("cfJGFrockA", {124, -36.59375, 0}, 771751936u);
    }
}

void gateContacts(World& world, bool later) {
    for (const auto& pack : world.level->packs) {
        if (!sameText(pack->shared->name(), "cfGenericCheckpointGate")) continue;
        for (auto& frame : pack->body->frames) {
            if (frame->body->shapes.empty()) continue;
            std::vector<physics::Shape> shapes;
            for (const auto index : frame->body->shapes) {
                auto shape = pack->body->body->shapes.at(index);
                if (shape.material == 26 && shape.priority == (later ? 50 : 210)) shape.priority = later ? 210 : 50;
                shapes.push_back(std::move(shape));
            }
            world.space->reshape(*frame, std::move(shapes));
        }
    }
}

constexpr GridPose kJG1Small[] = {
    {-1807, -3498, 149, 0xf194dbc6u},
    {-2970, -416, 344, 0xb6d962dbu},
    {3520, -1678, 283, 0xaf1a4ec8u},
};

void templeFlags(World& world, const pita::Level& file, bool ps2, const std::vector<Ref<Pack>>& flags) {
    const bool later = world.setup.rules.overdrive();
    if (flags.size() != (later ? 16u : 12u)) throw FormatError("unexpected JG3 flag count");
    // Later file order, original indices. Two of the twelve retained
    // places move, the others just have different rounding.
    constexpr uint8_t order[] = {0, 1, 2, 11, 4, 5, 10, 7, 13, 9, 15, 14};
    constexpr uint8_t round[] = {3, 4, 4, 2, 0, 0, 5, 2, 5, 4, 3, 2};
    std::vector<Ref<Pack>> target(later ? 12 : 16);
    for (size_t i = 0; i < std::size(order); ++i) {
        auto& pack = target[later ? i : order[i]];
        pack = flags[later ? order[i] : i];
        auto pose = pack->body->place;
        if (i == 1) pose.position += physics::V3{-461, 327, -36} * (later ? 0.03125 : -0.03125);
        if (i == 2) pose.position.x += later ? -4.8125 : 4.8125;
        if (!ps2)
            for (int axis = 0; axis < 3; ++axis)
                if (round[i] & (1 << axis)) pose.position[axis] += later ? -0.03125 : 0.03125;
        pack->setPlace(pose, false);
    }
    if (!later) {
        const auto add = [&](size_t i, physics::V3 at) {
            target[i] = extraInstance(world, file, flags.front()->shared->data);
            target[i]->setPlace({at, {}}, false);
        };
        add(3, {26.875, 46.96875, 2.5});
        add(6, {-113.71875, 39.625, 0});
        add(8, {117.28125, -23.21875, 18});
        add(12, {-67, 62.5, 4.34375});
    }
    auto& roots = world.level->packs;
    for (const auto& pack : flags) std::erase(roots, pack);
    roots.insert(roots.end(), target.begin(), target.end());
}

// Transylvania's later flag lists close up the holes in the
// original sixteen, then shift some of the surviving positions.
void arrangeFlags(World& world, const pita::Level& file, bool ps2, std::vector<Ref<Pack>>& flags,
                  std::span<const size_t> missing, std::span<const uint8_t> round,
                  std::span<const physics::V3> moves, std::span<const physics::V3> extra) {
    const bool later = world.setup.rules.overdrive();
    if (flags.size() != (later ? 16 : moves.size()) || round.size() != moves.size() ||
        extra.size() != missing.size() || missing.size() + moves.size() != 16)
        throw FormatError("unexpected flag placement");
    auto& roots = world.level->packs;
    if (later) {
        for (size_t i = std::size(missing); i-- > 0;) {
            std::erase(roots, flags[missing[i]]);
            flags.erase(flags.begin() + missing[i]);
        }
    }
    for (size_t i = 0; i < flags.size(); ++i) {
        auto pose = flags[i]->body->place;
        pose.position += moves[i] * (later ? 0.03125 : -0.03125);
        if (ps2)
            for (int j = 0; j < 3; ++j)
                if (round[i] & (1 << j)) pose.position[j] -= 0.03125;
        flags[i]->setPlace(pose, false);
    }
    if (later) return;
    for (size_t i = 0; i < std::size(missing); ++i) {
        auto p = extraInstance(world, file, flags.front()->shared->data);
        p->setPlace({extra[i] * 0.03125, {}}, false);
        flags.insert(flags.begin() + missing[i], p);
    }
    for (const auto& p : flags) std::erase(roots, p);
    roots.insert(roots.end(), flags.begin(), flags.end());
}

void mansionFlags(World& world, const pita::Level& file, bool ps2, std::vector<Ref<Pack>>& flags) {
    constexpr size_t missing[] = {3, 6, 7, 10, 15};
    constexpr uint8_t round[] = {5, 2, 4, 7, 0, 1, 6, 6, 4, 3, 1};
    constexpr physics::V3 moves[] = {
        {2742, 1237, 63}, {1257, 2041, -113}, {3703, 1097, 250}, {-1, -1, -1},
        {5772, 1539, 379}, {-1, 0, 0}, {3646, 2404, 286}, {3821, 1176, 389},
        {4367, 2180, 545}, {-1, -1, 0}, {-1, 0, 0},
    };
    constexpr physics::V3 extra[] = {
        {-2701, -1817, 178}, {-3394, -1783, 178}, {-2975, -1848, 177}, {-3055, -770, 177},
        {-3880, -200, 177},
    };
    arrangeFlags(world, file, ps2, flags, missing, round, moves, extra);
}

void graveyardFlags(World& world, const pita::Level& file, bool ps2, std::vector<Ref<Pack>>& flags) {
    constexpr size_t missing[] = {4, 5, 9, 10};
    constexpr uint8_t round[] = {4, 6, 0, 2, 3, 4, 6, 1, 0, 6, 0, 5};
    constexpr physics::V3 moves[] = {
        {0, 0, -1}, {0, -1, -1}, {0, 0, 0}, {0, -1, 0},
        {-1, -1, 0}, {0, 0, -1}, {0, -1, -1}, {436, -16, -202},
        {0, 0, 0}, {0, -1, -1}, {0, 0, 0}, {-1, 0, -1},
    };
    constexpr physics::V3 extra[] = {
        {-1846, -1043, -97}, {-4448, -2920, 205}, {-1960, 164, -89}, {-2922, -1806, 190},
    };
    arrangeFlags(world, file, ps2, flags, missing, round, moves, extra);
}

void castleFlags(World& world, const pita::Level& file, bool ps2, std::vector<Ref<Pack>>& flags) {
    constexpr size_t missing[] = {3, 9, 10};
    constexpr uint8_t round[] = {6, 0, 6, 4, 1, 2, 3, 6, 6, 0, 1, 0, 7};
    constexpr physics::V3 moves[] = {
        {0, -1, -1}, {-7218, 186, 32}, {0, -1, -1}, {0, 0, -1},
        {-1, 0, 0}, {911, 1979, -257}, {-2905, 1184, 75}, {0, -1, -1},
        {0, -1, -1}, {0, 0, 0}, {-1, 0, 0}, {0, 0, 0},
        {-1, -1, -1},
    };
    constexpr physics::V3 extra[] = {
        {3939, -1860, 64}, {2701, -370, 246}, {608, -1453, 160},
    };
    arrangeFlags(world, file, ps2, flags, missing, round, moves, extra);
}

enum class Course { Graveyard, Mansion, Rope, Temple, Canyon, Railway, Junkyard, Spaceport, Rocket };

void pointFlags(World& world, const pita::Level& file, bool xbox, bool ps2, Course course) {
    const bool graveyard = course == Course::Graveyard;
    const bool mansion = course == Course::Mansion;
    const bool rocket = course == Course::Rocket;
    const bool spaceport = course == Course::Spaceport;
    const bool temple = course == Course::Temple, canyon = course == Course::Canyon;
    const bool railway = course == Course::Railway, junkyard = course == Course::Junkyard;
    const auto sensor = canyon ? "dwflagSensor" : "rhflagSensor";
    const bool later = world.setup.rules.overdrive();
    auto& roots = world.level->packs;
    std::vector<Ref<Pack>> flags;
    for (const auto& pack : roots) {
        const auto& name = pack->shared->name();
        if (sameText(name, "rhflagSpawnPoint")) flags.push_back(pack);
        if (mansion && sameText(name, "cfTR1WinnersCircle")) {
            auto pose = pack->body->place;
            pose.position.z = later ? 47.5 : 47.375;
            pack->setPlace(pose, false);
        }
        if (!sameText(name, "cfGenericWinnerCircleANIM0") && !sameText(name, sensor)) continue;
        auto pose = pack->body->place;
        if (!xbox) pose.turn = {0.5, -0.5, -0.5, -0.5};
        if ((railway || junkyard) && xbox && sameText(name, sensor)) pose.position.z -= (junkyard ? 13.0 : 19.0) / 32;
        if (canyon && xbox && sameText(name, sensor)) pose.position.z -= 0.1875;
        if (mansion && xbox && later && sameText(name, sensor)) pose.position.z += 0.125;
        if (!mansion && !temple && !junkyard && xbox == later && !ps2) {
            const physics::V3 round = spaceport ? physics::V3{1, 1, 0} : physics::V3{railway || rocket || graveyard ? 0.0 : 1.0, rocket ? 1.0 : 0.0, 1};
            pose.position += round * (later ? -0.03125 : 0.03125);
        }
        pack->setPlace(pose, false);
        if (xbox != later || (xbox && !sameText(name, sensor))) continue;
        auto& root = *pack->root().body;
        const auto& source = pack->body->body->shapes;
        std::vector<physics::Shape> shapes;
        for (const auto index : root.body->shapes) {
            auto shape = source.at(index);
            if (shape.kind == physics::ShapeKind::Point && shape.radius == (later ? 4 : 7)) {
                shape.radius = later ? 7 : 4;
                if (canyon) {
                    shape.priority = later ? 211 : 99;
                    if (!later) shape.points.front() = rotateBack(pose.turn, {0, 0, 0.1875});
                }
                if (mansion && !later) shape.points.front() = rotateBack(pose.turn, {0, 0, -0.125});
                if ((railway || junkyard) && !later)
                    shape.points.front() = rotateBack(pose.turn, {0, 0, (junkyard ? 13.0 : 19.0) / 32});
                shape.type = later ? 4 : 0;
                shape.flags = later ? 144 : 128;
            }
            shapes.push_back(std::move(shape));
        }
        world.space->reshape(root, std::move(shapes));
    }
    if (xbox != later) return;
    if (graveyard) return graveyardFlags(world, file, ps2, flags);
    if (mansion) return mansionFlags(world, file, ps2, flags);
    if (temple) return templeFlags(world, file, ps2, flags);
    if (flags.size() != (later || spaceport || rocket ? 16u : canyon ? 15u : 14u)) throw FormatError("unexpected flag count");
    // DS2 drops the first two places. DS1 drops the ninth. DS4 drops the first and ninth.
    // JG1 drops the second and third places on the western bank.
    const size_t first = canyon ? 8 : (railway || junkyard) ? 0 : 1;
    if (later && !spaceport && !rocket) {
        for (int i = 0; i < (canyon ? 1 : 2); ++i) {
            const auto index = junkyard && i == 1 ? 7 : first;
            std::erase(roots, flags[index]);
            flags.erase(flags.begin() + static_cast<ptrdiff_t>(index));
        }
    }
    constexpr uint8_t ds1[] = {2, 1, 0, 0, 0, 2, 0, 2, 2, 6, 2, 4, 4, 7, 3};
    constexpr uint8_t jg1[] = {3, 3, 7, 6, 4, 2, 6, 5, 4, 0, 5, 4, 6, 4};
    constexpr uint8_t ds2[] = {2, 4, 5, 6, 4, 1, 3, 4, 0, 3, 0, 4, 5, 6};
    constexpr uint8_t ds4[] = {2, 0, 2, 0, 1, 0, 2, 0, 0, 2, 0, 0, 1, 0};
    constexpr uint8_t sp1[] = {6, 6, 2, 3, 2, 1, 3, 2, 4, 5, 6, 7, 0, 6, 2, 2};
    constexpr uint8_t sp2[] = {3, 1, 7, 1, 1, 5, 0, 6, 2, 0, 2, 6, 7, 0, 1, 0};
    const auto* round = rocket ? sp2 : spaceport ? sp1 : canyon ? ds1 : railway ? ds2 : junkyard ? ds4 : jg1;
    if (!ps2)
        for (size_t i = 0; i < flags.size(); ++i) {
            auto pose = flags[i]->body->place;
            for (int axis = 0; axis < 3; ++axis)
                if (round[i] & (1 << axis)) pose.position[axis] += later ? -0.03125 : 0.03125;
            flags[i]->setPlace(pose, false);
        }
    if (spaceport || rocket) return;
    if (junkyard && !later) {
        const auto insert = [&](size_t i, physics::V3 at) {
            auto pack = extraInstance(world, file, flags.front()->shared->data);
            pack->setPlace({at, {}}, false);
            roots.insert(std::ranges::find(roots, flags[i]), pack);
        };
        insert(0, {39.15625, -24.40625, 40});
        insert(7, {39.46875, -0.28125, 33});
        return;
    }
    if (canyon && !later) {
        auto pack = extraInstance(world, file, flags.front()->shared->data);
        pack->setPlace({{46.3125, 8.1875, 31.8125}, {}}, false);
        roots.insert(std::ranges::find(roots, flags[first]), pack);
        return;
    }
    if (!later) {
        const physics::V3 ds2Places[] = {{232.5, -0.375, 8.25}, {136.84375, 21.78125, 5.34375}};
        const physics::V3 jg1Places[] = {{-86.78125, -50.03125, 28.8125}, {-69.28125, 50.1875, 32.96875}};
        for (const auto at : railway ? std::span(ds2Places) : std::span(jg1Places)) {
            auto pack = extraInstance(world, file, flags.front()->shared->data);
            pack->setPlace({at, {}}, false);
            roots.insert(std::ranges::find(roots, flags[first]), pack);
        }
    }
}

// JG1, JG3, DS1 and DS2 have one large gate in both races and one
// more in the original. The small gates depend on the host.
void gatePair(World& world, const pita::Level& file, GridPose original, uint32_t xboxTurn, uint32_t hdTurn, int rounded) {
    auto& roots = world.level->packs;
    const bool later = world.setup.rules.overdrive();
    const auto mainGate = [](const Ref<Pack>& p) { return sameText(p->shared->name(), "cfGenericCheckpointGate"); };
    const physics::V3 base{original.x / 32.0, original.y / 32.0, original.z / 32.0};
    if (later)
        std::erase_if(roots, [&](const Ref<Pack>& p) { return mainGate(p) && p->body->place.position.x == base.x; });
    const auto it = std::ranges::find_if(roots, mainGate);
    if (it == roots.end()) throw FormatError("missing finish gate");
    auto pose = (*it)->body->place;
    pose.turn = physics::Q4(pita::arenaTurn(later ? hdTurn : xboxTurn, later));
    for (int axis = 0; axis < 3; ++axis)
        if (rounded & (1 << axis)) pose.position[axis] += later ? -0.03125 : 0.03125;
    (*it)->setPlace(pose, false);
    if (!later) {
        auto pack = extraInstance(world, file, (*it)->shared->data);
        pack->setPlace({base, physics::Q4(pita::arenaTurn(original.turn, later))}, false);
        roots.push_back(pack);
    }
}

// Ours: every fourth shelf of Boss Bash has the own weapon of whoever takes it. So have 70 of the 271 in the Xbox's arenas, always at the same places;
// the later versions hand it out by chance on any shelf
constexpr size_t kPersonalShelf = 4;
constexpr physics::V3 kBossGate{118.25, -35.1875, 0};  // where the later course has a small gate (race_rookie)

}  // namespace

// Boss Bash by the original's rules, which never had it: what those rules lack goes, as from the other twelve arenas
void originalBossBash(World& world, const pita::Level& file) {
    auto& roots = world.level->packs;
    const auto shelf = [](const Pack& pack) { return pack.kind() == 8 && pack.find("rh_unlockedWeaponSpawn", false); };
    if (world.setup.mode == pita::GameMode::Race) {
        // Two large gates, as everywhere on the Xbox
        const auto large = std::ranges::find_if(roots, [](const Ref<Pack>& p) { return sameText(p->shared->name(), "cfGenericCheckpointGate"); });
        const auto small = std::ranges::find_if(roots, [&](const Ref<Pack>& p) { return sameText(p->shared->name(), "mxSmGateF") && physics::squared(p->body->place.position - kBossGate) < 1; });
        if (large == roots.end() || small == roots.end()) throw FormatError("Boss Bash lacks a gate");
        constexpr double half = 0.7071067811865476;  // quarter turn about y, as between the two models everywhere
        const auto at = (*small)->body->place;
        const auto gate = extraInstance(world, file, (*large)->shared->data);
        gate->setPlace({at.position, multiply(at.turn, {half, 0, half, 0})}, false);
        roots.push_back(gate);
        gateContacts(world, false);
    }
    std::erase_if(roots, [&](const Ref<Pack>& p) { return laterProp(p->shared->name()); });
    size_t shelves = 0;
    for (const auto& p : roots) {
        if (shelf(*p) && ++shelves % kPersonalShelf == 0) setPersonalShelf(*p, true);
        if (sameText(p->shared->name(), "cfGenericWinnerCircleANIM0")) goal(world, *p, false);
    }
}

// An Xbox host names an arena dw_SP2_Arena, a later one rh_sp2_arena
bool inArena(const World& world, std::string_view place) {
    return world.setup.level.size() == 12 && sameText(std::string_view(world.setup.level).substr(3, 3), place);
}

void matchTurns(Pack& pack, std::span<const SceneryTurn> turns, bool later) {
    const auto& pose = pack.body->place;
    for (const auto& row : turns) {
        physics::V3 at{row.x / 32.0, row.y / 32.0, row.z / 32.0};
        if (physics::squared(at - pose.position) > 3.0 / 1024) continue;
        if (later)
            for (int i = 0; i < 3; ++i)
                if (row.round & (1 << i)) at[i] -= 0.03125;
        pack.setPlace({at, physics::Q4(pita::arenaTurn(later ? row.hd : row.xbox, later))}, false);
        break;
    }
}

namespace {

// The later fence keeps six corners of the original seventeen and
// doubles the contact radius. Restore the other corners from the local
// fence mesh, allowing for the inset from each visible edge.
void fence(World& world, Pack& pack, bool later) {
    auto& root = *pack.root().body;
    auto shape = pack.body->body->shapes.at(root.body->shapes.front());
    if (shape.points.size() != (later ? 17u : 6u)) return;
    const auto old = shape.points;
    shape.points.clear();
    shape.normals.clear();
    shape.radius = later ? 0.25 : 0.125;
    if (later) {
        for (auto i : {9, 7, 13, 11, 2, 0}) shape.points.push_back(old[i]);
    } else {
        struct Corner {
            uint8_t vertex;
            int8_t x, y, z;
        };
        constexpr Corner edges[] = {
            {130, 0, 2, 2}, {127, -1, 3, 3}, {177, 0, 2, 1}, {52, 0, 1, 1},
            {48, 1, -3, -3}, {35, 1, -3, -3}, {211, 0, 2, 2}, {121, 0, 2, -2},
            {130, 1, 3, 3}, {126, -1, 2, -1}, {168, -1, 2, -2}, {27, 1, -1, 1},
            {27, -1, -2, 3}, {28, 2, -2, -2}, {102, 2, -1, -1}, {146, 2, -2, -1},
            {121, -1, 3, -3},
        };
        const auto& mesh = *pack.shared->data.mesh;
        if (mesh.vertices.size() != 268) return;
        for (auto edge : edges) {
            const auto p = mesh.vertices.at(edge.vertex).position;
            shape.points.emplace_back((std::round(p[0] * 32) + edge.x) / 32, (std::round(p[1] * 32) + edge.y) / 32,
                                      (std::round(p[2] * 32) + edge.z) / 32);
        }
    }
    world.space->reshape(root, {shape});
}

void railwayScenery(World& world, bool later) {
    auto& roots = world.level->packs;
    constexpr SceneryTurn barrels[] = {{-391, 843, 102, 7, 0, 0}}, saloon[] = {{496, -105, 78, 2, 0x7c400000u, 0x7c200000u}};
    for (const auto& pack : roots) {
        const auto& name = pack->shared->name();
        if (sameText(name, "cfDS2KAKOCorralfencepieceA")) fence(world, *pack, later);
        if (sameText(name, "cfDS2FBarrell")) matchTurns(*pack, barrels, later);
        if (sameText(name, "cfDS2KSaloon0")) matchTurns(*pack, saloon, later);
        if (sameText(name, "jhDS2FWindmill0")) {
            auto pose = pack->body->place;
            pose.position = later ? physics::V3{-78.75, -0.65625, 8.3125} : physics::V3{-61.3125, -4, 8.3125};
            pack->setPlace(pose, false);
        }
    }

    // The original rockslide starts with four more rocks. All three
    // editions keep their batches for the slide's next release.
    if (later) {
        std::erase_if(roots, [](const Ref<Pack>& pack) {
            const auto& name = pack->shared->name();
            return sameText(name, "jhDS2RockFallRockB") || sameText(name, "jhDS2RockFallRockC") ||
                   (sameText(name, "jhDS2RockFallRockD") && pack->body->place.position.x == 9405.0 / 32);
        });
        return;
    }
    const auto rock = [&](std::string_view name, GridPose start) {
        auto p = world.makeBatch(name);
        if (!p) throw FormatError("missing rockslide batch");
        p->setPlace({{start.x / 32.0, start.y / 32.0, start.z / 32.0}, physics::Q4(pita::arenaTurn(start.turn, later))}, false);
        roots.push_back(p);
    };
    rock("jhDS2RockFallRockD", {9405, 1797, 1762, 0xe9879edfu});
    rock("jhDS2RockFallRockB", {8669, 2240, 1635, 0xe5200000u});
    rock("jhDS2RockFallRockC", {9058, 991, 1636, 0xe7000000u});
    rock("jhDS2RockFallRockC", {8868, 2181, 1645, 0xe0e00000u});
}

}  // namespace

namespace {

// The later tunnel has an extra rectangular contact at the seam.
// The original flag event has a separate invisible door trigger.
void tunnel(World& world, const pita::Level& file, bool xbox) {
    const bool flags = world.setup.mode == pita::GameMode::Flags;
    auto& roots = world.level->packs;
    const auto named = [&](std::string_view name) {
        const auto it = std::ranges::find_if(roots, [&](const auto& p) { return sameText(p->shared->name(), name); });
        if (it == roots.end()) throw FormatError("missing tunnel pack");
        return *it;
    };
    if (flags) {
        // Later files put the carriers on sheep instead of saucers.
        if (!xbox) {
            const auto sheep = named("dwSheepSpace");
            for (auto& p : roots)
                if (sameText(p->shared->name(), "dwSP2UFO0")) ufoFlags(*p, *sheep);
        }
        for (auto& p : roots) {
            const bool ufo = sameText(p->shared->name(), "dwSP2UFO0");
            if ((ufo && xbox) || (!xbox && sameText(p->shared->name(), "dwSheepSpace")))
                std::erase_if(p->funcs, [](const Ref<Func>& f) { return f->shared->className() == "rh_flagHandler"; });
        }
    }
    Ref<Pack> item;
    if (xbox) {
        std::erase_if(roots, [](const Ref<Pack>& p) { return sameText(p->shared->name(), "cfBlastDoorSensor"); });
        // The rocket has an unlinked, fixed root. Keep only the root.
        item = extraInstance(world, file, named("cfSP2KRocket0")->shared->data);
    } else {
        item = named("rhSP2TunnelBumpSmoother");
        std::erase(roots, item);
        if (!flags) return;
    }
    const auto& model = item->shared->data;
    const auto bytes = world.data().file("rtd/" + model.name + ".drp");
    if (!bytes) throw FormatError("missing tunnel model");
    auto data = std::make_shared<pita::Pack>(pita::readPack(*bytes, model.layout));
    data->name = xbox ? "rhSP2TunnelBumpSmoother" : "cfBlastDoorSensor";
    world.reshape(*item, data);
    item->hidden = true;
    auto shape = item->body->body->shapes.front();
    shape.normals.clear();
    if (xbox) {
        shape.points = {{14, -3, 0}, {-14, -3, 0}, {-14, 3, 0}, {14, 3, 0}};
        shape.radius = 0.25;
        item->setPlace({physics::V3{11699, 2778, -500} * 0.03125, physics::Q4(pita::arenaTurn(0xc9c153e6u, world.setup.rules.overdrive()))}, false);
    } else {
        shape.kind = physics::ShapeKind::Point;
        shape.points = {{}};
        shape.radius = 50;
        shape.flags = 128;
        item->body->kind = item->shared->kind = 3;
        item->setPlace({{153.5625, 5, 45}, {}}, false);
        auto* door = named("cfSP2BlastDoor")->find("jh_TriggeredDoor", false);
        if (!door) throw FormatError("missing blast door");
        blastDoorSensor(*item, *door);
    }
    world.space->reshape(*item->root().body, {shape});
    roots.push_back(item);
}

}  // namespace

void matchCastle(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool later = world.setup.rules.overdrive();
    if (race && xbox == later)
        gatePair(world, file, {1517, 2633, 96, 0x00000024u}, 0xe9c00000u, 0xe9e00000u, ps2 ? 0 : 3);
    constexpr GridPose small[] = {
        {-1579, 1701, 103, 0xb1fa56e1u},
        {2834, 2213, 64, 0xd0166787u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    castleScenery(world, file, xbox);
    if (world.setup.mode != pita::GameMode::Flags) return;
    if (!xbox && later)
        for (const auto& p : world.level->packs) {
            if (!sameText(p->shared->name(), "cfGenericWinnerCircleANIM0")) continue;
            p->setPlace({p->body->place.position, {0.5, -0.5, -0.5, -0.5}}, false);
        }
    if (later != xbox) return;
    std::vector<Ref<Pack>> flags;
    auto& roots = world.level->packs;
    for (auto& p : roots) {
        const auto n = lowerText(p->shared->name());
        if (n == "rhflagspawnpoint") flags.push_back(p);
        if (later) continue;  // placeCircle moves the Xbox goal and clears the fountain.
        if (n == "cftr3winnerscircle") p->setPlace({{17.375, 21.21875, 0.0625}, {}}, false);
        if (n != "cfgenericwinnercircleanim0") continue;
        p->setPlace({{17.375, 21.21875, 0.15625}, {0.5, -0.5, -0.5, -0.5}}, false);
    }
    castleFlags(world, file, ps2, flags);
    if (!later)
        for (const auto name : {"cfTR3FFountain", "cfFountainDragon", "jhTR3FountainWater"}) {
            if (const auto* data = world.data().pack(name))
                roots.push_back(extraInstance(world, file, *data));
        }
}

void matchGraveyard(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool later = world.setup.rules.overdrive();
    if (race && xbox == later)
        gatePair(world, file, {-5184, 960, 278, 0x91200000u}, 0x401fdff8u, 0x3fffe3f9u, 0);
    constexpr GridPose small[] = {
        {-3218, -2155, 2, 0x5a3f0d68u},
        {-5178, 979, 304, 0x3496ccd2u},
        {2929, 3260, -80, 0xa67fde96u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    graveyardScenery(world, file, xbox);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Graveyard);
}

void matchMansion(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool later = world.setup.rules.overdrive();
    if (race && xbox == later)
        gatePair(world, file, {8992, -264, 1518, 0x26800000u}, 0xbb400000u, 0xbb400000u, 0);
    constexpr GridPose small[] = {
        {471, 594, 428, 0x18151860u},
        {8992, -264, 1517, 0x18151860u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    for (auto& p : world.level->packs)
        if (sameText(p->shared->name(), "jhTR1ReboundPath")) {
            auto pose = p->body->place;
            pose.position.z = (later ? 324 : 325) / 32.0;
            p->setPlace(pose, false);
        }
    mansionScenery(world, file, xbox);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Mansion);
}

void matchLaunch(World& world, const pita::Level& file, bool xbox, bool ps2) {
    launchSolids(world, xbox);
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool later = world.setup.rules.overdrive();
    if (race && xbox == later)
        gatePair(world, file, {2286, -2179, 0, 0x1d200000u}, 0x89c00000u, 0x7fe00000u, 0);
    if (race && (xbox == later || ps2))
        for (const auto& p : world.level->packs)
            if (sameText(p->shared->name(), "cfGenericCheckpointGate") && p->body->place.position.x < 1) {
                const auto at = later ? physics::V3{5, 3449, 49} : physics::V3{-1264, 2922, 0};
                p->setPlace({at * 0.03125, physics::Q4(pita::arenaTurn(later ? 0x7fe00000u : 0x89c00000u, later))}, false);
            }
    constexpr GridPose small[] = {
        {-48, -3159, 160, 0x0014b000u},
        {-3139, -538, 0, 0xb6397ed9u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    if (!later) {
        std::erase_if(world.level->packs, [](const Ref<Pack>& p) {
            return sameText(p->shared->name(), "mxSP3RaceRampF") || sameText(p->shared->name(), "mxSP3Plug");
        });
    } else if (xbox && world.data().arenaContent() == ArenaContent::Xbox) {
        launchRoad(world, file);
    }
}

void matchRocket(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool later = world.setup.rules.overdrive();
    if (race && xbox == later)
        gatePair(world, file, {14765, 5802, -871, 0x76400001u}, 0xa5c0cfe7u, 0x9420f3edu, 0);
    if (race && (xbox == later || ps2))
        for (const auto& p : world.level->packs)
            if (sameText(p->shared->name(), "cfGenericCheckpointGate") && p->body->place.position.x < 0) {
                const auto at = later ? physics::V3{-3598, 963, 636} : physics::V3{-4251, -691, 718};
                p->setPlace({at * 0.03125, physics::Q4(pita::arenaTurn(later ? 0x9420f3edu : 0xa5c0cfe7u, later))}, false);
            }
    constexpr GridPose small[] = {
        {13039, 5875, -614, 0xaedc76b2u},
        {14943, 4097, -898, 0x33f80100u},
        {2303, -3349, 719, 0x59a1656au},
        {468, 3787, 643, 0xfa74c428u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Rocket);
    if (xbox == later) tunnel(world, file, xbox);
    rocketScenery(world, file, xbox, ps2);
    if (xbox || !originalContent(world)) return;
    originalGround(world);
    originalFlock(world, file);
    originalTarget(world, file);
}

void matchSpaceport(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool later = world.setup.rules.overdrive();
    if (race && xbox == later)
        gatePair(world, file, {4672, -2480, 147, 0x3f9f9fedu}, 0x84e0d3f9u, 0x84e0abf9u, 0);
    if (race && (xbox == later || ps2))
        for (const auto& p : world.level->packs)
            if (sameText(p->shared->name(), "cfGenericCheckpointGate") && p->body->place.position.x < 0) {
                const auto at = later ? physics::V3{-2825, 4468, 149} : physics::V3{-2755, 4470, 147};
                p->setPlace({at * 0.03125, physics::Q4(pita::arenaTurn(later ? 0x84e0abf9u : 0x84e0d3f9u, later))}, false);
            }
    constexpr GridPose small[] = {
        {1546, 2777, 39, 0xe4354391u},
        {4692, -1310, -42, 0xb5d98ed7u},
        {938, -3292, 35, 0xa5df3697u},
        {-2653, -4476, 155, 0x563c8d58u},
        {-3259, 41, 37, 0x377710ddu},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Spaceport);
    spaceportScenery(world, file, xbox, ps2);
}

void matchJunkyard(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool race = world.setup.mode == pita::GameMode::Race;
    const bool later = world.setup.rules.overdrive();
    if (race && xbox == later)
        gatePair(world, file, {2788, 2612, 278, 0x8c4107f1u}, 0x753ffc01u, 0x525ffc00u, 0);
    // The DS4 finish also moves, from the south bend to the west.
    if (race && (xbox == later || ps2))
        for (const auto& p : world.level->packs)
            if (sameText(p->shared->name(), "cfGenericCheckpointGate") && p->body->place.position.x < 0) {
                const auto at = later ? physics::V3{-3041, -583, -164} : physics::V3{-1613, -2435, -138};
                p->setPlace({at * 0.03125, physics::Q4(pita::arenaTurn(later ? 0x525ffc00u : 0x753ffc01u, later))}, false);
            }
    constexpr GridPose small[] = {
        {-1085, 2314, -144, 0xef14c3dbu},
        {2520, 942, 235, 0x2675c499u},
        {4080, 2357, 273, 0x49f8c916u},
        {1918, -2548, -104, 0x21952062u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Junkyard);
    if (xbox == later) junkyardScenery(world, file);
    if (!xbox && originalContent(world)) originalGround(world);
}

// PS2's TNT kegs break like any other barrel. They have to go off as they do on the other discs, one after another
static void tntKegs(World& world) {
    std::map<const SharedPack*, std::array<Ref<SharedFunc>, 2>> made;
    for (const auto& pack : world.level->packs) {
        const auto& name = pack->shared->name();
        if ((!sameText(name, "jhDS2TntF") && !sameText(name, "cfDS2TntB")) || pack->find("jh_Exploder", false)) continue;
        auto& [target, exploder] = made[pack->shared.get()];
        if (!exploder) {
            target = functionFor(world, "jh_DumbTarget", {});
            exploder = functionFor(world, "jh_Exploder", {
                {"m1_explosionPid", 0, std::string("jh_ExplosionTnt")}, {"m1_sleepTime", 0, 1.0f}, {"m1_destroyPack", 0, true},
                {"m1_destroyRootCar", 0, false}, {"m1_doRayTrace", 0, false}, {"m1_fragile", 0, false}, {"m1_maxImpactSpeed", 0, 50.0f},
                {"m1_maxImpactMass", 0, 256.0f}, {"m1_canChainReact", 0, true}});
            exploder->contactOrder = 1;
            for (const auto& shared : {target, exploder}) shared->place.position = {0, std::bit_cast<float>(0xb3c00000u), std::bit_cast<float>(0xbf3ff0acu)};
            const Ref<Command> fire = new Command(world);
            fire->target = exploder.get();
            pack->shared->whenDestroyed.push_back(fire);
        }
        addFunction(*pack, target, {{"m0_group", 0, 0}, {"m0_number", 0, 0}});
        addFunction(*pack, exploder);
    }
}

void matchRailway(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    const bool race = world.setup.mode == pita::GameMode::Race;
    if (race && xbox == later) {
        gatePair(world, file, {4477, 4176, 482, 0xa800c7e6u}, 0x7e0003ffu, 0x7de003ffu, ps2 ? 0 : 1);
        for (const auto& pack : world.level->packs)
            if (sameText(pack->shared->name(), xbox ? "cfDS2CheckPointsRace1" : "srcheckraceDS3"))
                pack->setPlace({{0, 0, later ? 0.0 : 52.0}, {}}, false);
    }
    constexpr GridPose small[] = {
        {-841, -489, 108, 0xab1c2aacu},
        {90, 3244, 264, 0xbfd76316u},
        {-3475, 2529, 79, 0xde558779u},
        {758, -2253, 74, 0x0014b000u},
        {4476, 4176, 496, 0x3f58cd16u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    if (xbox == later) railwayScenery(world, later);
    if (!xbox && originalContent(world)) originalFlock(world, file);
    if (ps2) tntKegs(world);
    if (world.setup.mode != pita::GameMode::Flags) return;
    pointFlags(world, file, xbox, ps2, Course::Railway);
    if (xbox != later) return;
    for (const auto& pack : world.level->packs) {
        if (!sameText(pack->shared->name(), "dwBridgeTrainFlagSensor")) continue;
        auto pose = pack->body->place;
        if (!ps2) pose.position += physics::V3{1, 1, 0} * (later ? -0.03125 : 0.03125);
        pack->setPlace(pose, false);
        auto& root = *pack->root().body;
        auto shape = pack->body->body->shapes.at(root.body->shapes.front());
        shape.type = later ? 4 : 0;
        shape.flags = later ? 144 : 128;
        world.space->reshape(root, {shape});
    }
}

void matchCanyon(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    const bool race = world.setup.mode == pita::GameMode::Race;
    if (race && xbox == later)
        gatePair(world, file, {2582, 2986, 632, 0xc3dffc0fu}, 0x7f5ff808u, 0x7f5ffc07u, ps2 ? 0 : 6);
    constexpr GridPose small[] = {
        {1733, -2645, 123, 0x0db4d436u},
        {2855, 2298, 537, 0xcb36d72du},
        {-2778, 2085, 530, 0x2895e4a2u},
    };
    hostProps(world, file, small);
    if (race && xbox == later) gateContacts(world, later);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Canyon);
    if (xbox != later) return;
    // Changed priority on the long fall trigger, not on the landing
    // surface. Rocks and ramps where rounding moves a far corner.
    constexpr SceneryTurn turns[] = {
        {47, 2994, 629, 6, 0x00007fdcu, 0x00007bddu},
        {-1206, 4291, 966, 1, 0xaf0646c8u, 0xaf0642c9u},
        {2422, 3587, 803, 6, 0xbec47a8fu, 0xbee47a90u},
        {1075, -1491, 313, 6, 0x7edf5c3du, 0x7ebf603du},
        {1047, -1346, 290, 0, 0x81019bd7u, 0x81219bd8u},
        {3924, -1932, 1840, 1, 0x80400000u, 0x80600000u},
        {1875, 279, 373, 3, 0xeb800015u, 0xeb800014u},
        {5796, -1077, 2400, 3, 0xe2a00000u, 0xe2c00000u},
        {3501, -1909, 197, 2, 0xf0a00014u, 0xf0c00014u},
    };
    for (const auto& pack : world.level->packs) {
        const auto& name = pack->shared->name();
        if (sameText(name, "jhDS1LongFallSensor")) {
            auto& frame = *pack->root().body;
            std::vector<physics::Shape> shapes;
            for (const auto index : frame.body->shapes) {
                auto shape = pack->body->body->shapes.at(index);
                if (shape.type == 5 && shape.material == 2) shape.priority = later ? 255 : 99;
                shapes.push_back(std::move(shape));
            }
            world.space->reshape(frame, std::move(shapes));
        } else if (!ps2 && (lowerText(name).starts_with("cfds1") || sameText(name, "rhDSFButtea") || sameText(name, "rhDS1stonerampsA"))) {
            matchTurns(*pack, turns, later);
        }
    }
}

void matchTemple(World& world, const pita::Level& file, bool xbox, bool ps2) {
    if (xbox == world.setup.rules.overdrive()) templeScenery(world, file, ps2);
    const bool later = world.setup.rules.overdrive();
    if (world.setup.mode == pita::GameMode::Race && xbox == later)
        gatePair(world, file, {1600, 2240, -32, 0x7dc00000u}, 0xea003fd4u, 0xea203fd5u, ps2 ? 0 : 5);
    constexpr GridPose small[] = {{1600, 2240, -32, 0xf1f4d7c8u}};
    hostProps(world, file, small);
    if (world.setup.mode == pita::GameMode::Race && xbox == later) gateContacts(world, later);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Temple);
}

void matchRopeCourse(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    if (world.setup.mode == pita::GameMode::Race && xbox == later)
        gatePair(world, file, {-2976, -416, 321, 0x45bfa807u}, 0xbe5fa413u, 0xcc5fb814u, 0);
    if (xbox == later) matchBridge(world, file, ps2);
    hostProps(world, file, kJG1Small);
    if (world.setup.mode == pita::GameMode::Race && xbox == later) gateContacts(world, later);
    if (world.setup.mode == pita::GameMode::Flags) pointFlags(world, file, xbox, ps2, Course::Rope);
}

void matchJungle(World& world, const pita::Level& file, bool xbox, bool ps2) {
    const bool later = world.setup.rules.overdrive();
    if (world.setup.mode == pita::GameMode::Race && xbox == later) race(world, file, later);
    hostProps(world, file, kJG2Small);
    if (world.setup.mode == pita::GameMode::Race && xbox == later) gateContacts(world, later);
    constexpr uint8_t flags[] = {0, 1, 1, 0, 0, 0, 2, 0, 4, 2, 2, 3, 0, 2, 1, 0};
    size_t flag = 0;
    for (const auto& pack : world.level->packs) {
        const auto& name = pack->shared->name();
        if (sameText(name, xbox ? "cfflagSensor1" : "cfGenericWinnerCircleANIM0"))
            goal(world, *pack, xbox);
        if (!xbox && later) continue;  // PS2 already rounded when read
        if (sameText(name, xbox ? "jhJG2SinkingBridge1" : "dwJG2SinkingBridge1"))
            crossing(world, *pack, true, later);
        if (sameText(name, xbox ? "cfJG2Terrain" : "dwJG2Terrain"))
            crossing(world, *pack, false, later);
        auto place = pack->body->place;
        auto& at = place.position;
        if (sameText(name, "rhflagSpawnPoint") && !ps2 && flag < std::size(flags)) {
            const uint8_t axes = flags[flag++];
            for (int i = 0; i < 3; ++i)
                if (axes & (1 << i)) at[i] += later ? -0.03125 : 0.03125;
        } else if (sameText(name, "cfJG2FSlabA0") && at.x == (later ? 25.59375 : 24.0625) && at.y < -62) {
            at += physics::V3{-49, ps2 ? -523.0 : -524.0, -67} * (later ? 0.03125 : -0.03125);
        } else if (sameText(name, "cfVenusFlyTrap") && at.x == 162) {
            place.turn = physics::Q4(pita::arenaTurn(later ? 2241855488u : 2239758336u, later));
        } else if (sameText(name, "cfJG2treeb") && at.y == 126.6875) {
            // A small change of tilt moves the far end of the trunk.
            if (!ps2) at += physics::V3{1, 0, 1} * (later ? -0.03125 : 0.03125);
            place.turn = physics::Q4(pita::arenaTurn(later ? 2141194227u : 2143292403u, later));
        } else if (sameText(name, "cfJG2treec") && at.x == 136.59375) {
            if (!ps2) at.z += later ? -0.03125 : 0.03125;
            place.turn = physics::Q4(pita::arenaTurn(later ? 136309760u : 138405888u, later));
        } else {
            continue;
        }
        pack->setPlace(place, false);
    }
}

}  // namespace rerun::world
