#include "world/match_layout.h"
#include "world/match_castle.h"

#include <algorithm>
#include <cmath>

#include "data/disc.h"
#include "io/text.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
#include "pita/arena_poses.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/scenery_hull.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::Shape;
using physics::V3;

const SceneryHull kHull(50), kLaterGoal(255);

using Corner = SceneryHull::Corner;

#include "world/castle_contacts.inc"
#include "world/castle_turns.inc"

// The two carts use the same trigger, command to the tilter and
// sounds. Only the angles, timing and the impulse differ in TR3.
void cartFunctions(Pack& cart) {
    auto& world = cart.world;
    const auto* source = world.data().cartMechanism();
    if (!source || source->functions.size() != 2) throw FormatError("missing hay cart mechanism");
    auto& mechanism = world.sharedPack(*source);
    for (const auto& half : mechanism.funcs) {
        if (!half->made) throw FormatError("missing hay cart function");
        auto values = half->data->values;
        const auto set = [&](std::string_view key, auto value) {
            const auto it = std::ranges::find(values, key, &pita::Value::name);
            if (it == values.end()) throw FormatError("unexpected hay cart fields");
            it->data = value;
        };
        if (half->className() == "jh_Tilter") {
            set("m1_backwardAngle", -14.324f);
            set("m1_tiltForwardTime", 2.5f);
        } else if (half->className() == "jh_SimpleLauncher") {
            set("m1_pushForce", 40.f);
            set("m1_launcheeDirFactor", 0.25f);
            set("m1_launcherDirFactor", 0.75f);
            set("m1_denyRelaunchTime", 1.f);
            set("m1_cancelCollisionsTime", 1.f);
            set("m1_setCanFly", false);
        } else throw FormatError("unexpected hay cart function");
        Fields fields(values, mechanism.objects, half->name);
        half->load(fields);
        Ref<Func> func = half->made->make(world);
        func->shared = half;
        func->frame = cart.frames.at(half->frame).get();
        cart.funcs.push_back(func);
    }
}

void hayCart(Pack& cart, bool later) {
    cart.shared->startsAsleep = cart.body->body->startsAsleep;
    auto& pivot = *cart.body->frames.at(1);
    const auto& shapes = cart.body->body->shapes;
    if (shapes.size() != (later ? 2u : 1u)) throw FormatError("unexpected hay cart contacts");
    auto deck = shapes.back();
    if (deck.points.size() != 24) throw FormatError("unexpected hay cart deck");
    // Corresponding ends of the bevels in the two 1/32 contact grids.
    constexpr int ends[][2] = {{238, 188}, {234, 184}, {240, 189}, {232, 183}, {227, 179}, {-134, -110}};
    for (auto& p : deck.points) {
        const auto end = std::ranges::find_if(ends, [&](const auto& pair) { return pair[!later] == p.x * 32; });
        if (end == std::end(ends)) throw FormatError("unexpected hay cart bevel");
        p.x = (*end)[later] / 32.0;
        p.y = later ? 0 : -0.03125;
        if (std::abs(double(p.z)) == 76.0 / 32 || std::abs(double(p.z)) == 77.0 / 32)
            p.z = (p.z < 0 ? -1 : 1) * (later ? 76 : 77) / 32.0;
    }
    deck.radius = later ? 0.325f : 0.25f;
    if (later) {
        std::erase_if(cart.funcs, [](const Ref<Func>& f) {
            return f->shared->className() == "jh_SimpleLauncher" || f->shared->className() == "jh_Tilter";
        });
        cart.world.space->reshape(pivot, {deck});
    } else {
        cartFunctions(cart);
        const auto mechanism = physics::packData(*cart.world.data().cartMechanism());
        cart.world.space->reshape(pivot, {mechanism.shapes.at(0), deck});
    }
    physics::jointOf(pivot).recall({later ? 0.35f : 0.f});
    cart.setPlace({V3{2281, later ? 481.0 : 482.0, 48} * 0.03125,
                   physics::Q4(pita::arenaTurn(later ? 0x89c00000u : 0x8f200000u, later))}, false);
}

void drawbridge(Pack& pack, Pack* gate, bool later) {
    auto& hinge = *pack.body->frames.at(1);
    physics::jointOf(hinge).recall({later ? 0.f : 1.41f});
    pack.setPlace({V3{343, later ? 232.0 : 233.0, later ? 210.0 : 211.0} * 0.03125,
                   physics::Q4(pita::arenaTurn(later ? 0xe1ff9425u : 0xe1df9026u, later))}, false);
    const auto* trigger = pack.find(later ? "rh_flagSensor" : "rtf_sensor", false);
    if (!trigger) throw FormatError("missing drawbridge trigger");
    if (gate) {
        gate->setPlace({{later ? 19.875 : 19.90625, 18.625, 0},
                        physics::Q4(pita::arenaTurn(later ? 0xe2c00000u : 0xe2a00000u, later))}, false);
        if (later) {
            auto sound = bridgeSound(*trigger);
            gate->funcs.clear();
            driveSensors(pack, *gate, sound);
        } else {
            const auto* sensor = gate->find("rtf_sensor", false);
            if (!sensor) throw FormatError("missing portcullis trigger");
            auto sound = portcullisSound(*sensor);
            gate->funcs.clear();
            auto drop = gateSignal(*gate, false);
            auto raise = gateSignal(*gate, true);
            flagTrigger(pack, *drop, *raise, sound);
        }
    }
    std::erase_if(pack.funcs, [&](const Ref<Func>& f) { return f.get() == trigger; });
    if (!later) {
        // Xbox deck box (0,0,0.5) ± (3,0.5,7), in the later
        // frame's coordinates (z + 6.5, -y, x).
        auto shape = std::make_shared<physics::SoftShape>();
        shape->centre = {7, 0, 0};
        shape->half = {7, 0.5, 3};
        shape->setForm({0, physics::SoftForm::Curved});
        hinge.soft = std::make_shared<physics::Soft>();
        hinge.soft->shape = std::move(shape);
    }
}

// The two posts have the same four lower rings. The top four
// keep their cross sections and change height. Local up is z on
// the original post and x on the later one.
void winnerPost(Pack& pack, bool later) {
    auto& world = pack.world;
    const auto bytes = world.data().file("rtd/" + std::string(pack.shared->name()) + ".drp");
    if (!bytes) throw FormatError("missing castle flag post");
    auto rig = std::make_shared<pita::Pack>(pita::readPack(*bytes, pack.shared->data.layout));
    if (rig->frames.size() != 8 || !rig->mesh || rig->mesh->vertices.size() != 1378)
        throw FormatError("unexpected castle flag post");
    const int axis = later ? 2 : 0;
    const auto height = [&](Vec3& point) {
        constexpr float rings[][2] = {
            {16.32793045f, 11.38406372f}, {25.90810394f, 16.45293808f},
            {27.87276077f, 17.49243927f}, {27.9986248f, 17.55903625f},
        };
        for (const auto& pair : rings)
            if (point[axis] == pair[!later]) point[axis] = pair[later];
    };
    for (auto& object : rig->objects) {
        if (!object.mesh) continue;
        if (object.mesh.get() != rig->mesh) throw FormatError("unexpected flag post detail");
        for (auto& v : object.mesh->vertices)
            if (v.frame == 0) height(v.position);
        for (auto& outline : object.mesh->outlines) {
            if (outline.frameCounts.empty()) continue;
            for (size_t i = 0; i < outline.frameCounts.front(); ++i) height(outline.positions.at(i));
        }
    }
    rig->frames[1].rest.position[axis] = later ? 14.73312473f : 25.24203873f;
    rig->frames[6].rest.position[axis] = later ? 16.90483284f : 27.41374588f;
    rig->frames[7].rest.position[2] = later ? 5.06341362f : 5.08625412f;
    world.reshape(pack, rig);

    // The wheel's own coordinates agree. The post follows the local
    // up axis. Index the corresponding vertices in the installed mesh.
    const auto hull = [&](bool post, std::span<const Corner> corners) {
        auto shape = (later ? kLaterGoal : kHull).make();
        if (!post) shape.radius = 0.25;
        for (auto& c : corners) {
            V3 v(rig->mesh->vertices.at(c.vertex).position);
            const V3 offset(c.x, c.y, c.z);
            const V3 by = post && !later ? V3{offset.z, offset.x, offset.y} : offset;
            for (int i = 0; i < 3; ++i) v[i] = (std::round(v[i] * 32) + by[i]) / 32;
            shape.points.push_back(v);
        }
        return shape;
    };
    std::vector<Shape> post{later ? hull(true, kShortPost) : hull(true, kTallPost)};
    if (!later) {
        // On the later disc the scoring trigger shares the post's root.
        auto trigger = pack.body->body->shapes.at(1);
        if (trigger.kind != physics::ShapeKind::Point) throw FormatError("unexpected flag trigger");
        trigger.radius = 4;
        trigger.type = 0;
        trigger.priority = 99;
        trigger.flags = Shape::kSolid;
        post.push_back(std::move(trigger));
    }
    world.space->reshape(*pack.root().body, std::move(post));
    world.space->reshape(*pack.body->frames.at(6), {later ? hull(false, kShortWheel) : hull(false, kTallWheel)});
    pack.setPlace(pack.body->place, false);

    // Six tracks of 61 poses use a four-second sawtooth on Xbox
    // and the flag goal's beat signal on both later discs.
    wheelKeys(pack, later);
    if (later) {
        std::erase_if(pack.funcs, [](const Ref<Func>& f) {
            const auto name = f->shared->className();
            return name == "rtf_signal" || name == "jh_SmartSignal";
        });
    } else {
        wheelClock(pack);
        wheelSpin(pack);
    }
}

void wall(Pack& pack, bool later) {
    const auto& old = pack.body->body->shapes;
    if (old.size() != (later ? 85u : 75u)) throw FormatError("unexpected castle wall");
    std::vector<Shape> shapes(old.begin(), old.begin() + 23);
    if (later) {
        for (int i : {80, 79, 78, 84, 83, 82, 81}) shapes.push_back(old[i]);
        kHull.append(shapes, *pack.shared->data.mesh, kNewWall, kNewWallPieces);
        std::rotate(shapes.begin() + 26, shapes.begin() + 30, shapes.begin() + 32);
        shapes.insert(shapes.end(), old.begin() + 36, old.begin() + 78);
    } else {
        kHull.append(shapes, *pack.shared->data.mesh, kOldWall, kOldWallPieces);
        shapes.insert(shapes.end(), old.begin() + 33, old.end());
        for (int i : {25, 24, 23, 31, 30, 29, 28}) shapes.push_back(old[i]);
    }
    pack.world.space->reshape(*pack.root().body, std::move(shapes));
}

void liquid(Pack& pack, bool later, bool moat) {
    auto shape = pack.body->body->shapes.at(0);
    shape.radius = later ? 1 : moat ? 0.125 : 0.25;
    shape.priority = later ? 210 : 50;
    for (auto& p : shape.points) p.z += (moat ? 1 : 0.75) * (later ? -1 : 1);
    pack.world.space->reshape(*pack.root().body, {shape});
}

void trunk(Pack& pack, bool later, bool tall) {
    auto shape = pack.body->body->shapes.at(0);
    shape.radius = tall ? (later ? 2.75 : 3.5) : (later ? 3 : 4);
    shape.priority = later ? 200 : 50;
    shape.material = later ? 27 : 26;
    if (!tall && later) {  // as the later trees stand: their turn is not quite a quarter, and which way they lean is whether a wheel takes them for ground
        const auto stands = physics::Q4(pita::arenaTurn(0x14b000, true));
        shape.points = {rotate(stands, {6, 0, -0.5}), rotate(stands, {6, 0, 0})};
    } else if (!tall) {
        shape.points[1] = {8, 0, 0};
    }
    // Keep the trunk on its local axis. Ten trees on the eastern
    // bank have individual rotations, including two adjacent bases
    // which change the ordering by position when rounded.
    if (tall) {
        const auto& pose = pack.body->place;
        for (const auto& row : kTrees) {
            V3 at{row.x / 32.0, row.y / 32.0, row.z / 32.0};
            if (physics::squared(pose.position - at) > 3.0 / 1024) continue;
            if (later)
                for (int i = 0; i < 3; ++i)
                    if (row.round & (1 << i)) at[i] -= 0.03125;
            pack.setPlace({at, pose.turn}, false);
            const auto target = physics::Q4(pita::arenaTurn(later ? row.hd : row.xbox, later));
            const V3 start = later ? V3{8, 0, -0.25} : V3{0.25, 0, 8};
            shape.points[0] = rotateBack(pose.turn, rotate(target, start));
            shape.points[1] = rotateBack(pose.turn, rotate(target, later ? V3{10, 0, 0} : V3{0, 0, 10}));
            break;
        }
    }
    pack.world.space->reshape(*pack.root().body, {shape});
}

}  // namespace

void castleScenery(World& world, const pita::Level& file, bool xbox) {
    const bool later = world.setup.rules.overdrive();
    if (xbox != later) return;
    auto& roots = world.level->packs;
    const bool flags = world.setup.mode == pita::GameMode::Flags;
    const bool race = world.setup.mode == pita::GameMode::Race;
    std::erase_if(roots, [&](const auto& p) {
        const auto n = lowerText(p->shared->name());
        if (later) return race && n == "cftr3catapult";
        return n == "mxtr3rampext" || (!flags && n == "dwportcullis");
    });
    Pack* bridge = nullptr;
    Pack* gate = nullptr;
    for (auto& p : roots) {
        const auto n = lowerText(p->shared->name());
        if (n == (later ? "jhtr3teeteringhaycart" : "dwtr3teeteringhaycart")) hayCart(*p, later);
        if (n == (later ? "jhtr3smashingdrawbridge1" : "dwtr3smashingdrawbridge1")) bridge = p.get();
        if (n == (later ? "jhportcullis" : "dwportcullis")) gate = p.get();
        if (flags && n == (later ? "cftr3genericwinnercircleanim" : "cfgenericwinnercircleanim0")) winnerPost(*p, later);
        if (n == "cftr3outerwall") wall(*p, later);
        if (n == "cftr3skydome") {
            std::vector<Shape> shapes;
            if (!later) kHull.append(shapes, *p->shared->data.mesh, kSky, kSkyPieces);
            world.space->reshape(*p->root().body, std::move(shapes));
        }
        if (n == "cftr3bog" || n == "dwtr3bog" || n == "dwtr3moat") liquid(*p, later, n == "dwtr3moat");
        if (n == "cftr3treestraightc1" || n == "cftr3treestraighta1") trunk(*p, later, n == "cftr3treestraighta1");
        if (n == "cftr3fouterrampart" || n == "cftr3mountaina1" || n == "cftr3mountainr" || n == "cftr3castle") matchTurns(*p, kCastleTurns, later);
    }
    if (later && world.data().arenaContent() == ArenaContent::Xbox) castleRamp(world, file);
    if (later && !flags) {
        const auto* source = world.data().pack("jhPortcullis");
        if (!source) throw FormatError("missing jhPortcullis");
        auto p = extraInstance(world, file, *source);
        gate = p.get();
        roots.push_back(p);
    }
    if (!bridge || (!gate && (flags || later))) throw FormatError("missing castle crossing");
    drawbridge(*bridge, gate, later);
    if (!later && race) {
        const auto* source = world.data().pack("jhTR3Catapult2");
        if (!source) throw FormatError("missing jhTR3Catapult2");
        auto p = extraInstance(world, file, *source);
        p->setPlace({V3{4095, 2017, 35} * 0.03125, physics::Q4(pita::arenaTurn(0x401f8409u, later))}, false);
        roots.push_back(p);
    }
}

}  // namespace rerun::world
