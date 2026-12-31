#include <algorithm>
#include <bit>
#include <cstring>

#include "data/disc.h"
#include "funcs/path.h"
#include "funcs/walker.h"
#include "io/text.h"
#include "pita/pack.h"
#include "world/made_functions.h"
#include "world/match_layout.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Gate {
    std::string_view name;
    float at[3], turn[4];
    float halfWidth;
};
struct Stand {
    int16_t x, y, z;
    float w, turn;  // about z
};

#include "world/match_flock.inc"

// An instance of a local pack with only those of its functions that `keep` wants. `data` is a copy of the pack for all that are made of it
template <class Keep>
pita::Level instanceOf(const pita::Level& file, const pita::Pack& model, const std::shared_ptr<pita::Pack>& data, Keep keep) {
    const auto it = std::ranges::find(file.instances, &model, &pita::Instance::pack);
    if (it == file.instances.end() || it->parent != pita::kNothing) throw FormatError("missing model of the flock");
    pita::Level one;
    one.instances.push_back(*it);
    one.instances.front().firstObject = 0;
    one.instances.front().pack = data.get();
    const size_t fixed = 1 + 2 * model.frames.size();
    std::vector<uint32_t> functions;
    for (size_t i = 0; i < fixed + model.functions.size(); ++i) {
        if (i >= fixed) {
            const auto function = model.functions[i - fixed];
            const auto& object = model.objects.at(function);
            if (!keep(object.behaviour ? object.behaviour->name : object.info->name)) continue;
            functions.push_back(function);
        }
        one.objects.push_back(file.objects.at(it->firstObject + i));
        one.objects.back().instance = 0;
    }
    data->functions = std::move(functions);
    return one;
}

Ref<Pack> make(World& world, const pita::Level& one, const std::shared_ptr<pita::Pack>& data) {
    world.sharedPack(*data).shape = data;
    std::vector<Ref<Pack>> made;
    world.make(one, made);
    return made.at(0);
}

std::shared_ptr<pita::Pack> copyOf(World& world, std::string_view name) {
    const auto* model = world.data().pack(name);
    const auto bytes = model ? world.data().file("rtd/" + model->name + ".drp") : std::nullopt;
    if (!bytes) throw FormatError("missing model of the flock");
    return std::make_shared<pita::Pack>(pita::readPack(*bytes, model->layout));
}

template <class T, class Shared>
std::pair<T&, Shared&> add(Pack& pack, std::string_view name) {
    const auto* made = findFuncClass(name);
    Ref<SharedFunc> shared = made->makeShared(pack.world);
    shared->made = made;
    Ref<Func> func = made->make(pack.world);
    func->shared = shared;
    func->frame = pack.frames.front().get();
    pack.funcs.push_back(func);
    return {static_cast<T&>(*func), static_cast<Shared&>(*shared)};
}

std::vector<uint8_t>& words(pita::Object& object, uint16_t offset) {
    const auto it = std::ranges::find(object.values, offset, &pita::Value::offset);
    if (it == object.values.end()) throw FormatError("unexpected sheep");
    return std::get<std::vector<uint8_t>>(it->data);
}
template <class T>
void put(pita::Object& object, uint16_t block, uint16_t offset, T value) {
    auto& to = words(object, block);
    if (offset < block || offset - block + sizeof value > to.size()) throw FormatError("unexpected sheep");
    std::memcpy(to.data() + (offset - block), &value, sizeof value);
}

// A way on a local pack that has nothing but such gates. Group 1 is that of the sheep
Ref<Pack> wayPack(World& world, const pita::Level& file, std::string_view like, std::string_view name, std::span<const Gate> gates,
              std::span<const float> lengths, bool straight, uint32_t group = 1) {
    const auto data = copyOf(world, like);
    data->name = name;
    if (group)
        for (const uint16_t at : {0x3d, 0x3e}) put<uint8_t>(data->objects.at(data->root), 0x08, at, 0);  // kind and mobility
    auto pack = make(world, instanceOf(file, *world.data().pack(like), data, [](std::string_view) { return false; }), data);
    std::vector<CheckPoint*> points;
    for (const auto& gate : gates) {
        auto [next, g] = add<CheckPoint, SharedCheckPoint>(*pack, "rtf_check_point");
        g.name = gate.name;
        g.place = {{gate.at[0], gate.at[1], gate.at[2]}, {gate.turn[0], gate.turn[1], gate.turn[2], gate.turn[3]}};
        g.halfWidth = gate.halfWidth;
        g.free = 2;
        g.height = 8;
        g.pull = 0.75f;
        g.flags = {1, 0, 0, 0};
        points.push_back(&next);
    }
    for (size_t i = 0; i < lengths.size(); ++i) {
        auto [link, shared] = add<Path, SharedPath>(*pack, "rtf_path");
        link.from = points[i];
        link.to = points[(i + 1) % points.size()];
        link.length = lengths[i];
        link.along = 64;
        link.number1f = 2;
        shared.cost = 100;
        // The first two in DS2 are the only ones that a driver may use
        shared.flags = {0, uint8_t(group && straight && i < 2 ? 0 : 3), uint8_t(straight), 0};
        points[i]->pathsOut.emplace_back(&link);
        points[(i + 1) % points.size()]->pathsOut.emplace_back(&link);
    }
    // At these gates the file has the path that leads away first
    const auto swapped = !group ? std::vector<size_t>{} : straight ? std::vector<size_t>{22, 28} : std::vector<size_t>{2, 4};
    for (const size_t i : swapped) std::swap(points.at(i)->pathsOut.at(0), points[i]->pathsOut.at(1));
    if (!straight) std::swap(points[0]->pathsOut.at(0), points[0]->pathsOut.at(1));
    addFunction(*pack, functionFor(world, "jh_DumbTarget", {}), {{"m0_group", 0, int32_t(group)}, {"m0_number", 0, 0}});
    pack->setPlace({}, false);
    world.level->packs.push_back(pack);
    return pack;
}

// The later sheep with the original's body: one box instead of a ball to roll on, and its own weight
std::shared_ptr<pita::Pack> sheepBody(World& world, std::string_view model, bool space) {
    auto data = copyOf(world, model);
    auto& self = data->objects.at(data->root);
    put<uint8_t>(self, 0x08, 0x3d, 5);
    put<uint8_t>(self, 0x08, 0x44, 0);
    put<uint8_t>(self, 0x08, 0x46, space ? 0x88 : 0xc8);
    put<uint8_t>(self, 0x08, 0x49, 1);  // it comes back after a second
    if (space && world.setup.rules.overdrive()) {  // the middle of the original's picture
        put(self, 0x08, 0x30, 0.17900005f);
        put(self, 0x08, 0x38, 0.138499975f);
    }
    auto& root = data->objects.at(data->frames.front().object);
    put(root, 0x14, 0x14, 100.0f);
    for (uint16_t i = 0; i < 3; ++i) put(root, 0x14, uint16_t(0x18 + 4 * i), 155.884567f);
    put(root, 0x14, 0x24, 2.5f);
    put<uint8_t>(root, 0x14, 0x30, space ? 0x62 : 0xe2);
    put<uint8_t>(root, 0x14, 0x31, space ? 0x72 : 0xf2);
    put(root, 0x5c, 0x68, 4.0f);
    put(root, 0x5c, 0x6c, 11.0f);
    const auto held = std::ranges::find(root.values, uint16_t{0x0c}, &pita::Value::offset);
    if (held == root.values.end()) throw FormatError("unexpected sheep");
    auto& shapes = std::get<pita::References>(held->data);
    if (shapes.size() != 2) throw FormatError("unexpected sheep");
    shapes.resize(1);
    auto& box = data->objects.at(shapes.front());
    box.info = pita::findClass("cld_hull");
    std::erase_if(box.values, [](const pita::Value& v) { return v.offset >= 0x14; });
    put(box, 0x08, 0x08, 0.5f);
    put<uint8_t>(box, 0x08, 0x0c, 23);
    put<uint8_t>(box, 0x08, 0x0d, 200);
    put<uint8_t>(box, 0x08, 0x0e, 0);
    put<uint8_t>(box, 0x08, 0x0f, 4);
    std::vector<uint8_t> points;
    constexpr float high = 7.0f / 32, low = -6.0f / 32;
    constexpr float corners[][3] = {{-0.5f, 0.25f, high}, {0.5f, 0.25f, high}, {0.5f, -0.25f, high}, {-0.5f, -0.25f, high},
                                    {-0.5f, -0.25f, low}, {-0.5f, 0.25f, low}, {0.5f, 0.25f, low}, {0.5f, -0.25f, low}};
    points.resize(sizeof corners);
    std::memcpy(points.data(), corners, sizeof corners);
    box.values.push_back({{}, 0x14, std::move(points)});
    box.values.push_back({{}, 0x24, std::vector<uint8_t>{}});
    return data;
}

// The original's running target on the body of the later one: what it touches with, its weight and the place of its middle, which is
// between the feet there and in the belly here
std::shared_ptr<pita::Pack> targetBody(World& world) {
    auto data = copyOf(world, "dwRunTarget");
    data->name = "jhSP2RunningTarget";
    auto& self = data->objects.at(data->root);
    for (const auto& [at, value] : std::initializer_list<std::pair<uint16_t, uint8_t>>{{0x3d, 11}, {0x3e, 0x40}, {0x44, 0}, {0x45, 0}, {0x46, 0xc9}, {0x47, 8}, {0x48, 0}, {0x49, 0}})
        put<uint8_t>(self, 0x08, at, value);
    for (auto& value : self.values)
        if (value.offset == 0x60) value.data = pita::References{};
    auto& root = data->objects.at(data->frames.front().object);
    put(root, 0x14, 0x14, 9000.0f);
    for (uint16_t i = 0; i < 3; ++i) put(root, 0x14, uint16_t(0x18 + 4 * i), std::bit_cast<float>(0x48183b24u));
    put(root, 0x14, 0x24, 3.0f);
    put<uint8_t>(root, 0x14, 0x2a, 0);
    put<uint8_t>(root, 0x14, 0x30, 0xc2);
    put<uint8_t>(root, 0x14, 0x31, 0x9a);
    put(root, 0x5c, 0x68, 14.0f);
    put(root, 0x5c, 0x6c, 11.0f);
    // Its lowest point touches the ground 3.5 below the middle, the original's 0.15625
    constexpr float up = 3.5f - 0.15625f;
    float centre;
    std::memcpy(&centre, words(root, 0x5c).data() + 15 * 4, sizeof centre);
    put(root, 0x5c, 0x5c + 15 * 4, centre + up);
    for (auto& object : data->objects)
        if (object.mesh)
            for (auto& v : object.mesh->vertices)
                if (v.frame == 0) v.position[2] += up;
    for (size_t i = 1; i < data->frames.size(); ++i)
        if (data->frames[i].parent == 0) data->frames[i].rest.position[2] += up;
    const auto held = std::ranges::find(root.values, uint16_t{0x0c}, &pita::Value::offset);
    auto& shapes = std::get<pita::References>(held->data);
    if (shapes.size() != 2) throw FormatError("unexpected running target");
    const auto hull = [&](size_t i, float radius, uint8_t material, uint8_t type, std::span<const int16_t> corners) {
        auto& shape = data->objects.at(shapes[i]);
        shape.info = pita::findClass("cld_hull");
        std::erase_if(shape.values, [](const pita::Value& v) { return v.offset >= 0x14; });
        put(shape, 0x08, 0x08, radius);
        const uint8_t header[] = {material, 50, type, 0x84};
        for (uint16_t k = 0; k < 4; ++k) put(shape, 0x08, uint16_t(0x0c + k), header[k]);
        std::vector<uint8_t> points(corners.size() * sizeof(float));
        for (size_t k = 0; k < corners.size(); ++k) {
            const float at = corners[k] / 32.0f;
            std::memcpy(points.data() + k * sizeof at, &at, sizeof at);
        }
        shape.values.push_back({{}, 0x14, std::move(points)});
        shape.values.push_back({{}, 0x24, std::vector<uint8_t>{}});
    };
    hull(0, 0.5f, 16, 0, kTargetFeet);
    hull(1, 1, 11, 4, kTargetHead);
    return data;
}

}  // namespace

// A target runs round and round on an island of SP2, and whoever hits it on the head sends a saucer to a car. The later games have one that
// wanders about and holds health instead (dwRunTarget). By the original's rules or with its content everybody gets the original's way,
// values and contacts on the later one's model. The sound of its feet is only on the Xbox discs.
void originalTarget(World& world, const pita::Level& file) {
    const auto way = wayPack(world, file, "dwSP2UFOCirclePathHigh", "dwSP2WanderingTargetPath0", kTargetGates, kTargetLengths, true, 0);
    way->setPlace({{273.625, 20.75, 3.5625}, {}}, false);
    const auto body = targetBody(world);
    auto one = instanceOf(file, *world.data().pack("dwRunTarget"), body, [](std::string_view kind) { return kind.ends_with("rtf_biped"); });
    auto pack = make(world, one, body);
    const auto place = [](const Ref<SharedFunc>& func) {
        func->place.position = {-0.03125, std::bit_cast<float>(0xb0bbbd2eu), std::bit_cast<float>(0xc030b000u)};
    };
    const auto leads = functionFor(world, "jh_PathController", {{"m1_useTargetedPath", 0, false}, {"m1_targetGroupId", 0, 5}, {"m1_targetNumber", 0, 2}, {"m1_2dDistances", 0, false}});
    place(leads);
    constexpr float half = 0x1.6a09e6p-1f;
    leads->place.turn = {half, 0, 0, half};
    addFunction(*pack, leads, {{"m0_pathPack", 0, pita::Reference{0}}}, {way});
    const auto follows = functionFor(world, "jh_PathFollower", {
        {"m1_lockToPath", 0, false}, {"m1_pathStep", 0, 0.01f}, {"m1_pathStart", 0, 0.0f}, {"m1_pathStartOffset", 0, 0.0f},
        {"m1_pathGcOffset", 0, Vec3{}}, {"m1_thrust", 0, 120.0f}, {"m1_torque", 0, 2.0f}, {"m1_distanceTolerance", 0, 10.0f},
        {"m1_linDamping", 0, Vec3{20, 20, 0}}, {"m1_angDamping", 0, Vec3{1, 1, 1}}, {"m1_stabilizeSpeed", 0, 5.0f}, {"m1_2dOnly", 0, true},
        {"m1_leaveGroundMsgs", 0, pita::References{}}, {"m1_touchGroundMsgs", 0, pita::References{}}});
    place(follows);
    follows->stepList = follows->contactOrder = 1;
    addFunction(*pack, follows);
    // Of the ten saucers the eighth hears it, one of those that attack
    size_t number = 0;
    const Ref<Command> sends = new Command(world);
    for (const auto& p : world.level->packs)
        if (sameText(p->shared->name(), "dwSP2UFO0") && ++number == 8) sends->target = p->find("jh_Ufo", false);
    if (!sends->target) throw FormatError("missing saucer");
    const auto hears = functionFor(world, "jh_SimpleSensor", {{"m1_sensorId", 0, 1}, {"m1_onlyVehicles", 0, false}, {"m1_cancelCollisions", 0, false}, {"m1_contactMsgs", 0, pita::References{}}});
    hears->contactOrder = 1;
    addFunction(*pack, hears, {{"m0_contactMsgs", 0, pita::References{0}}}, {sends});
    pack->setPlace({{273.625, 20.75, 6.3125}, {}}, false);
    world.level->packs.push_back(pack);
}

// The original has fifteen sheep in a pen that flee from the cars and follow a way of their own; the later games have four or five free
// ones that a planner drives. By the original rules, and in a match open to the Xbox disc, everybody gets the fifteen: places, way,
// function values and body from the Xbox files, the model from the installed disc. Its rtf_biped moves the legs only.
void originalFlock(World& world, const pita::Level& file) {
    const bool space = inArena(world, "SP2");
    const std::string_view name = space ? "dwSheepSpace" : "dwSheep";
    auto& roots = world.level->packs;
    std::erase_if(roots, [&](const Ref<Pack>& pack) { return sameText(pack->shared->name(), name); });
    if (space) wayPack(world, file, "dwSP2UFOCirclePathHigh", "jhSP2SheepPath", kIslandGates, kIslandLengths, false);
    else wayPack(world, file, "jhDS2TeleportCameraPath", "jhDS2SheepPath0", kPenGates, kPenLengths, true);

    const auto body = sheepBody(world, name, space);
    // The later discs have one of its bleats and the sound of a hit, not the other bleats and the cry.
    const auto* cry = [&]() -> const pita::Object* {
        for (const auto& object : body->objects)
            if (object.info && object.info->id == pita::kSound && sameText(object.text(0x30), "ds2sheepbleatb")) return &object;
        throw FormatError("missing bleat");
    }();
    const auto sound = [&](const char* title, float loud, float nearest) {
        pita::Object out;
        out.info = cry->info;
        out.values = std::vector<pita::Value>(cry->values);
        for (auto& value : out.values)
            if (auto* text = std::get_if<std::string>(&value.data)) *text = title;
        put(out, 0x14, 0x14, loud);
        put(out, 0x14, 0x1c, nearest);
        put(out, 0x14, 0x20, 4 * nearest);
        return out;
    };
    body->keepEngine();
    const auto bleat = uint32_t(body->objects.size());
    const auto far = space ? 16.0f : 8.0f;
    auto first = sound("ds2sheepbleatb", space ? 0.5f : 1.0f, far), second = sound("ds2sheephit", 1, 16);
    body->objects.push_back(std::move(first));
    body->objects.push_back(std::move(second));

    Ref<SharedFunc> mind, way, notes;
    const Values nowhere{pita::Value{"m0_pathPack", 0, pita::Reference{pita::kNothing}}};
    const auto place = [](SharedFunc& func) {
        func.place.position = {std::bit_cast<float>(0x3f22651au), std::bit_cast<float>(0xbaf2d200u), std::bit_cast<float>(0x3dca7cd0u)};
    };
    const auto one = instanceOf(file, *world.data().pack(name), body,
                                [](std::string_view kind) { return kind.ends_with("rtf_biped") || kind.ends_with("dwSpeedLiner"); });
    for (const auto& stand : space ? std::span<const Stand>(kIslandSheep) : std::span<const Stand>(kPenSheep)) {
        auto pack = make(world, one, body);
        if (!mind) {
            using pita::Reference;
            const Values values{
                {"m1_minForwardSpeed", 0, 10.0f}, {"m1_maxForwardSpeed", 0, 25.0f}, {"m1_minTurnSpeed", 0, 5.0f}, {"m1_maxTurnSpeed", 0, 20.0f},
                {"m1_stabilizeSpeed", 0, 30.0f}, {"m1_linDamping", 0, Vec3{5, 5, 5}}, {"m1_angDamping", 0, Vec3{10, 10, 10}},
                {"m1_maxClimbAngle", 0, 75.0f}, {"m1_pathScale", 0, 8192.0f}, {"m1_flockScale", 0, 25.0f}, {"m1_decrowdScale", 0, 4096.0f},
                {"m1_fleeScale", 0, 10.0f}, {"m1_escapeScale", 0, 8.0f}, {"m1_minFlockRadius", 0, 20.0f}, {"m1_maxFlockRadius", 0, 8192.0f},
                {"m1_decrowdRadius", 0, space ? 6.0f : 3.0f}, {"m1_fleeRadius", 0, 30.0f}, {"m1_stunThreshold", 0, 750.0f},
                {"m1_puntThreshold", 0, 10.0f}, {"m1_controlChangeTime", 0, 1.0f}, {"m1_jumpChance", 0, 0.25f}, {"m1_jumpSpeed", 0, 150.0f},
                {"m1_jumpSpeedOffset", 0, 15.0f}, {"m1_jumpCount", 0, 10}, {"m1_jumpCountOffset", 0, 5}, {"m1_jumpDelay", 0, 1.5f},
                {"m1_walkAnimKeyFrameId", 0, 1}, {"m1_jumpAnimKeyFrameId", 0, 3}, {"m1_flyAnimKeyFrameId", 0, 2}, {"m1_animSignalId", 0, 0},
                {"m1_walkAnimGsvScale", 0, 0.0075f}, {"m1_jumpAnimTimeScale", 0, 1.0f}, {"m1_flyAnimTimeScale", 0, 0.25f},
                {"m1_walkAnimTime", 0, 0.4658f}, {"m1_jumpAnimTime", 0, 0.4658f}, {"m1_flyAnimTime", 0, 0.4658f},
                {"m1_bleetDelay", 0, space ? 15.0f : 25.0f}, {"m1_bleetDelayOffset", 0, space ? 5.0f : 10.0f}, {"m1_cryChance", 0, 0.25f},
                {"m1_bleetSound", 0, Reference{pita::kNothing}}, {"m1_bleetSoundB", 0, Reference{bleat}}, {"m1_bleetSoundC", 0, Reference{bleat}},
                {"m1_hitCarSound", 0, Reference{bleat + 1}}, {"m1_crySound", 0, Reference{pita::kNothing}},
            };
            mind = functionFor(world, "jh_Sheep", values, pack->shared->objects);
            mind->stepList = mind->contactOrder = 1;
            place(*mind);
            way = functionFor(world, "jh_PathController", {{"m1_useTargetedPath", 0, true}, {"m1_targetGroupId", 0, 1}, {"m1_targetNumber", 0, 0}, {"m1_2dDistances", 0, false}});
            const Values marks{{"m1_canFly", 0, false}, {"m1_canJump", 0, false}, {"m1_canSink", 0, false}, {"m1_canBurn", 0, true},
                               {"m1_canTunnel", 0, false}, {"m1_isBurning", 0, false}, {"m1_isFrozen", 0, false}, {"m1_isFlattened", 0, false},
                               {"m1_allowTunnellers", 0, false}, {"m1_shatterShouldIgnore", 0, false}};
            notes = functionFor(world, "jh_MetadataFlagger", marks);
        }
        addFunction(*pack, notes);
        addFunction(*pack, way, nowhere);
        addFunction(*pack, mind);
        const auto step = [](int v) { return v / 32.0; };
        pack->setPlace({{step(stand.x), step(stand.y), step(stand.z)}, {stand.w, 0, 0, stand.turn}}, false);
        roots.push_back(pack);
    }
}

}  // namespace rerun::world
