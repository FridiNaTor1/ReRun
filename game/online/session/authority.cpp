#include "online/session/authority.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "data/disc.h"
#include "funcs/coins.h"
#include "funcs/grenade.h"
#include "funcs/harpoon.h"
#include "funcs/laser_bolt.h"
#include "funcs/match_parts.h"
#include "funcs/thrown.h"
#include "funcs/planner.h"
#include "funcs/shelf.h"
#include "io/text.h"
#include "online/net/link.h"
#include "online/session/wire.h"
#include "sim_rate.h"
#include "world/match_layout.h"
#include "world/world.h"

namespace rerun::online::session {
namespace {
using namespace wire;
using Role = world::ActorRole;
constexpr uint8_t kNone = 255;
constexpr int kMostFlags = 4;  // on a car
constexpr size_t kWeaponRows = 40;   // more than there are weapons
// A place counts as taken for eight seconds after a car came back there. With more of them the oldest stay out
constexpr size_t kStarts = 32;
constexpr uint32_t kTaken = 8 * world::World::kStepsPerSecond;
constexpr size_t kCarsPerTurn = 8;  // 90 bytes each, leaving room for the rest of a datagram

void real(Packet& out, float value) { put(out, std::bit_cast<uint32_t>(value), 4); }

float real(ByteReader& in, float limit = 1e6f) {
    const float v = in.f32();
    if (!std::isfinite(v) || std::abs(v) > limit) throw FormatError("invalid host number");
    return v;
}

void vector(Packet& out, const physics::V3& v) {
    real(out, v.x.value()), real(out, v.y.value()), real(out, v.z.value());
}

physics::V3 vector(ByteReader& in) { return {real(in), real(in), real(in)}; }

void motion(Packet& out, const world::Pack& pack) {
    const auto& pose = pack.root().place();
    vector(out, pose.position);
    for (auto a : {pose.turn.w, pose.turn.x, pose.turn.y, pose.turn.z}) real(out, a.value());
    vector(out, pack.root().speed().linear);
    vector(out, pack.root().speed().angular);
    real(out, pack.life);
}

void motion(ByteReader& in, auto& actor) {
    actor.pose = {vector(in), {real(in), real(in), real(in), real(in)}};
    const auto& q = actor.pose.turn;
    const double length = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
    if (length < 0.98 || length > 1.02) throw FormatError("invalid host turn");
    actor.speed = {vector(in), vector(in)};
    actor.life = real(in);
}

void move(world::Pack& pack, const auto& from) {
    if (!pack.isRoot() || !pack.active || !from.active) return;
    if (std::memcmp(&pack.root().place(), &from.pose, sizeof from.pose) || std::memcmp(&pack.root().speed(), &from.speed, sizeof from.speed)) {
        pack.world.space->correctMotion(*pack.body, from.pose, from.speed);
    }
    pack.life = from.life;
}

// Each flock occupies at most fifteen common slots. A dropped packet
// can postpone a pose, but cannot permanently leave a surplus animal.
constexpr unsigned kSlots = 15;

uint16_t roster(const world::ActorNumbers& ids) {
    uint16_t mask = 0;
    for (unsigned slot = 0; slot < kSlots; ++slot) {
        const auto* pack = world::as<world::Pack>(ids.find(ids.sheep(slot)));
        if (pack && pack->active) mask |= 1u << slot;
    }
    return mask;
}

bool pen(const world::Func& gate) {
    const auto& name = gate.pack()->shared->name();
    return sameText(name, "jhDS2SheepPath0") || sameText(name, "jhSP2SheepPath");
}

// Xbox has a hull. Later models have two balls or a capsule and
// a ball, one that was run over a flat hull of four points. All their
// contact geometry is on the root frame.
Packet contacts(const world::Pack& pack) {
    Packet out;
    const auto& frame = *pack.root().body;
    const auto count = frame.own ? frame.own->size() : frame.body->shapes.size();
    if (!count || count > 2) return {};
    out.push_back(static_cast<uint8_t>(count));
    for (size_t i = 0; i < count; ++i) {
        const auto& shape = frame.own ? frame.own->at(i) : pack.body->body->shapes.at(frame.body->shapes[i]);
        if (shape.points.size() > 8) return {};
        out.push_back(static_cast<uint8_t>(shape.kind));
        out.push_back(shape.material);
        out.push_back(shape.priority);
        out.push_back(shape.type);
        out.push_back(shape.flags);
        real(out, shape.radius.value());
        out.push_back(static_cast<uint8_t>(shape.points.size()));
        for (const auto& point : shape.points) vector(out, point);
    }
    return out;
}

std::vector<physics::Shape> contacts(ByteReader& in) {
    using Kind = physics::ShapeKind;
    const auto count = in.u8();
    if (!count || count > 2) throw FormatError("invalid flock contacts");
    std::vector<physics::Shape> shapes(count);
    for (auto& shape : shapes) {
        shape.kind = static_cast<Kind>(in.u8());
        shape.material = in.u8();
        shape.priority = in.u8();
        shape.type = in.u8();
        shape.flags = in.u8();
        shape.radius = real(in, 8);
        const auto n = in.u8();
        if (shape.radius <= 0 || shape.type > 3 || (shape.flags & physics::Shape::kBends) ||
            !((shape.kind == Kind::Point && n == 1) || (shape.kind == Kind::Line && n == 2) ||
              (shape.kind == Kind::Hull && n >= 4 && n <= 8))) throw FormatError("invalid sheep shape");
        for (unsigned j = 0; j < n; ++j) {
            const auto point = vector(in);
            if (physics::squared(point) > 256) throw FormatError("invalid sheep point");
            shape.points.push_back(point);
        }
    }
    return shapes;
}

void sheep(world::World& game, world::ActorNumbers& ids, uint16_t mask, const Authority::Other& from) {
    unsigned slot = 0;
    while (slot < kSlots && ids.sheep(slot) != from.number) ++slot;
    if (slot == kSlots || !(mask & (1u << slot)) || !from.active) return;
    auto* pack = world::as<world::Pack>(ids.find(from.number));
    if (!pack) {
        // Both arenas have unlinked roots in the level. Copy the
        // receiver's model with its own animation and behaviour.
        auto* sample = world::as<world::Pack>(ids.find(ids.sheep(0)));
        if (!sample) return;
        auto extra = world::extraInstance(game, game.arenaFile(), sample->shared->data);
        if (!ids.bindSheep(slot, *extra)) return;
        game.level->packs.push_back(extra);
        pack = extra.get();
    }
    if (!pack->isRoot()) return;
    if (!pack->active) {
        pack->setPlace(from.pose);
        pack->activateNow();
    }
    pack->hidden = from.hidden;
    move(*pack, from);
    const auto& original = pack->body->body->shapes;
    if (original.empty()) return;
    auto shapes = from.contacts;
    for (size_t i = 0; i < shapes.size(); ++i) {
        if (shapes[i].material >= game.materials.list.size()) return;
        // Contact messages still resolve through local pack data.
        shapes[i].source = original[std::min(i, original.size() - 1)].source;
    }
    auto& frame = *pack->root().body;
    const auto same = [](const physics::Shape& a, const physics::Shape& b) {
        return a.kind == b.kind && a.material == b.material && a.priority == b.priority &&
               a.type == b.type && a.flags == b.flags && a.radius == b.radius &&
               a.points.size() == b.points.size() &&
               !std::memcmp(a.points.data(), b.points.data(), a.points.size() * sizeof(physics::V3));
    };
    const auto& current = frame.own ? *frame.own : original;
    if (!std::ranges::equal(current, shapes, same)) game.space->reshape(frame, std::move(shapes));
}

bool moves(Role role) { return role == Role::Spawn || role == Role::Trap || role == Role::Sheep; }

bool sent(Role role) {
    return moves(role) || role == Role::Gate || role == Role::FlagPlace || role == Role::FlagGoal || role == Role::Shelf;
}

funcs::Weapon* held(world::Pack& car) {
    if (const auto* driver = funcs::plannerOf(car))
        for (const auto& weapon : driver->weapons)
            if (weapon && weapon->slot == 3) return weapon.get();
    return nullptr;
}

// Only use a model, batch or flag controller that the local level supplies.
// A missing source may itself be in a later turn of the host's updates.
void create(world::World& game, world::ActorNumbers& ids, const Authority::Other& from) {
    if (!from.active || from.event.empty() || ids.find(from.number)) return;
    if (from.role == Role::Trap) {
        auto* trap = ids.restoreTrap(game, from.number, from.event);
        if (!trap) return;
        trap->setPlace(from.pose);
        trap->setSpeed(from.speed);
        trap->activateNow();
        return;
    }
    if (from.role != Role::Spawn) return;
    auto* source = world::as<world::Pack>(ids.find(from.source));
    if (!source || !source->body) return;
    if (from.event == "flag") {
        auto* spawner = dynamic_cast<world::FlagSpawner*>(source->find("rh_flagSpawnController", false));
        if (!spawner || game.setup.mode != pita::GameMode::Flags) return;
        if (auto* flag = spawner->spawn(1, &from.pose, from.speed)) {
            ids.received(from.source, from.event, from.serial, *flag);
            flag->activateNow();
        }
        return;
    }
    if (game.setup.coins())
        if (auto* coin = world::coins::received(*source, from.event, from.pose, from.speed)) {
            ids.received(from.source, from.event, from.serial, *coin);
            coin->activateNow();
            return;
        }
    std::string_view batch = from.event;
    if (batch == funcs::kGrenadeEvent)
        batch = game.data().hasBatch("jh_PineappleGrenade") ? "jh_PineappleGrenade" : "dw_Grenade";
    if (!game.data().hasBatch(batch)) return;
    const auto shot = game.makeBatch(batch);
    if (!shot || !shot->isRoot() || shot->kind() == 6 || shot->kind() == 7 ||
        !ids.received(from.source, from.event, from.serial, *shot)) return;
    shot->setPlace(from.pose);
    shot->setSpeed(from.speed);
    auto* weapon = held(*source);
    if (from.fuse > 0) funcs::restoreGrenadeFuse(*shot, from.fuse);
    shot->sendSpawned(&source->root(), weapon);
    if (auto* fuse = shot->find("jh_NuclearMine", false)) {
        const world::Ref<world::Command> command = new world::Command(game);
        fuse->receive(*command, {});
    }
    // These launchers assign ownership directly, outside Spawned.
    for (const auto& func : shot->funcs) {
        if (auto* bolt = dynamic_cast<funcs::LaserBolt*>(func.get())) {
            bolt->by = source;
            bolt->weapon = weapon;
        } else if (auto* harpoon = dynamic_cast<funcs::Harpoon*>(func.get())) {
            harpoon->by = source;
            harpoon->weapon = weapon;
        }
    }
    shot->activateNow();
    for (const auto& func : shot->funcs)
        if (auto* thrown = dynamic_cast<funcs::Thrown*>(func.get())) thrown->flying(*source, weapon);
}

}  // namespace

wire::Packet Authority::send(uint64_t revision, uint32_t step, const world::World& game, const world::ActorNumbers& ids, size_t& cursor, world::ActorNumber& last) {
    using namespace wire;
    auto out = header(Objects, revision);
    put(out, step, 4);
    put(out, game.random.state(), 4);
    put(out, game.result.wonAtStep, 4);
    put(out, game.result.winner ? ids.number(game.matchCars.at(*game.result.winner).get()) : 0, 8);
    put(out, roster(ids), 2);
    put(out, game.result.over, 1);
    std::vector<std::pair<uint32_t, size_t>> starts;  // steps ago, place
    for (size_t i = 0; i < std::min<size_t>(game.startPlaces.size(), 256); ++i)
        if (const float used = game.startPlaces[i].used; used > 0)
            if (const auto ago = static_cast<uint32_t>((game.time() - used) * world::World::kStepsPerSecond + 0.5f); ago < kTaken) starts.emplace_back(ago, i);
    std::ranges::sort(starts);
    starts.resize(std::min(starts.size(), kStarts));
    put(out, starts.size(), 1);
    for (const auto& [ago, place] : starts) put(out, place, 1), put(out, ago, 1), put(out, game.startPlaces[place].by, 1);
    const auto size = game.matchCars.size();
    // After the last step there is no next turn. Send the complete standings
    // once on the reliable stream, including cars outside this turn.
    const auto count = game.result.over ? size : std::min(size, kCarsPerTurn);
    put(out, count, 1);
    for (size_t k = 0; k < count; ++k) {
        const size_t index = cursor++ % size;
        auto& car = *game.matchCars[index];
        const auto& row = game.result.standings[index];
        put(out, ids.number(&car), 8);
        const auto* carrier = game.setup.flags() ? dynamic_cast<const world::FlagCarrier*>(car.find("rh_flagHandler", false)) : nullptr;
        const auto flags = static_cast<unsigned>(carrier ? std::clamp(carrier->flagsCarried(), 0, kMostFlags) : 0);
        put(out, unsigned(car.active && !car.withdrawn) | unsigned(game.clock.isOut(index)) << 1 | flags << 2, 1);
        put(out, car.returns, 1);
        motion(out, car);
        auto* weapon = held(car);
        put(out, weapon ? weapon->common().name : kNone, 1);
        real(out, weapon ? weapon->next : 0);
        real(out, weapon ? weapon->ammo().left : 0);
        for (const auto score : {row.score, row.gates, row.deaths, row.place}) put(out, static_cast<uint32_t>(score), 4);
    }
    // Continue at the first larger number even when a projectile has disappeared.
    // A moving object needs 67 bytes plus its name and spawn information.
    // Retry a record that would cross the boundary on the next turn.
    const auto& all = ids.entries();
    auto next = all.upper_bound(last);
    for (size_t left = all.size(); !game.result.over && left && out.size() + 66 <= Link::kDatagram; --left) {
        if (next == all.end()) next = all.begin();
        const auto& [number, actor] = *next++;
        if (!sent(actor.role) || !actor.object) {
            last = number;
            continue;
        }
        const auto* gate = world::as<world::Func>(actor.object.get());
        const auto* pack = world::as<world::Pack>(actor.object.get());
        if (!gate && (!pack || !pack->body)) continue;
        if (gate && pen(*gate)) continue;
        const bool spawn = actor.role == Role::Spawn;
        Packet shapes;
        if (actor.role == Role::Sheep) {
            if (!pack->isRoot() || !pack->active) continue;
            shapes = contacts(*pack);
            if (shapes.empty()) continue;
        }
        if (spawn && (!pack->isRoot() || !actor.source || !actor.serial)) continue;
        std::string_view event;
        if (spawn) event = actor.event;
        if (actor.role == Role::Trap) event = pack->shared->name();
        if (event.size() > 255) continue;
        const bool grenade = spawn && event == funcs::kGrenadeEvent;
        const float fuse = grenade ? funcs::grenadeFuse(*pack) : 0;
        if (grenade && fuse <= 0) continue;
        const size_t payload = actor.role == Role::Sheep ? shapes.size() : 1 + event.size() + (spawn ? 12 : 0) + (grenade ? 4 : 0);
        if (moves(actor.role) && out.size() + 66 + payload > Link::kDatagram) break;
        last = number;
        put(out, number, 8);
        put(out, static_cast<uint8_t>(actor.role), 1);
        if (gate) {
            put(out, !gate->switchedOff, 1);
        } else {
            put(out, unsigned(pack->active) | (unsigned(pack->hidden) << 1), 1);
            if (actor.role == Role::Shelf) put(out, funcs::offerOn(*pack), 2);
            if (moves(actor.role)) {
                motion(out, *pack);
                if (actor.role == Role::Sheep) {
                    out.insert(out.end(), shapes.begin(), shapes.end());
                    continue;
                }
                if (spawn) {
                    put(out, actor.source, 8);
                    put(out, actor.serial, 4);
                }
                put(out, event.size(), 1);
                out.insert(out.end(), event.begin(), event.end());
                if (grenade) real(out, fuse);
            }
        }
    }
    if (game.result.over) {
        const auto rows = std::min(game.weaponPoints.size(), kWeaponRows);
        put(out, rows, 1);
        for (size_t i = 0; i < rows; ++i) {
            const auto& [picture, points] = game.weaponPoints[i];
            const auto length = std::min<size_t>(picture.size(), 255);
            put(out, length, 1);
            out.insert(out.end(), picture.begin(), picture.begin() + static_cast<std::ptrdiff_t>(length));
            put(out, static_cast<uint32_t>(points), 4);
        }
    }
    if (out.size() > (game.result.over ? Link::kReliable : Link::kDatagram)) throw std::logic_error("host state too large");
    return out;
}

Authority Authority::read(ByteReader& in) {
    Authority out{};
    const size_t from = in.at();
    out.step = in.u32();
    out.random = in.u32();
    out.wonAt = in.u32();
    out.winner = wire::number(in);
    out.flock = in.u16();
    if (out.flock >= (1u << kSlots)) throw FormatError("invalid sheep roster");
    const auto over = in.u8(), starts = in.u8();
    if (starts > kStarts) throw FormatError("invalid host state");
    for (size_t i = 0; i < starts; ++i) {
        const auto place = in.u8(), ago = in.u8(), by = in.u8();
        if (ago >= kTaken || (i && ago < out.starts.back().ago)) throw FormatError("invalid host start");
        out.starts.push_back({place, ago, by});
    }
    const auto count = in.u8();
    if (!out.step || over > 1 || count > (over ? match::kMaxPlayers : kCarsPerTurn))
        throw FormatError("invalid host state");
    out.over = over;
    for (size_t i = 0; i < count; ++i) {
        auto& car = out.cars.emplace_back();
        car.number = wire::number(in);
        const auto active = in.u8();
        if (!car.number || active >> 2 > kMostFlags) throw FormatError("invalid host car");
        car.active = active & 1, car.out = active & 2, car.flags = active >> 2;
        car.returns = in.u8();
        motion(in, car);
        car.weapon = in.u8();
        car.next = real(in, 1e15f);
        car.ammo = real(in);
        car.score = std::bit_cast<int32_t>(in.u32());
        car.gates = std::bit_cast<int32_t>(in.u32());
        car.deaths = std::bit_cast<int32_t>(in.u32());
        car.place = std::bit_cast<int32_t>(in.u32());
        if (car.place < 0 || car.place >= int(match::kMaxPlayers)) throw FormatError("invalid host place");
        for (const int number : {car.score, car.gates, car.deaths})  // those of a whole team are added up
            if (number < -wire::kMostPoints || number > wire::kMostPoints) throw FormatError("invalid host score");
    }
    if (over) {
        const auto rows = in.u8();
        if (rows > kWeaponRows) throw FormatError("invalid weapon table");
        for (size_t i = 0; i < rows; ++i) {
            const auto name = in.bytes(in.u8());
            const auto points = std::bit_cast<int32_t>(in.u32());
            // With a path it would be a file of the disc
            if (std::ranges::any_of(name, [](uint8_t c) { return c < 32 || c == '\\'; })) throw FormatError("invalid weapon picture");
            if (points < -wire::kMostPoints || points > wire::kMostPoints) throw FormatError("invalid host score");
            out.weapons.emplace_back(std::string(name.begin(), name.end()), points);
        }
        if (in.left()) throw FormatError("trailing final state");
    }
    while (in.left()) {
        auto& actor = out.others.emplace_back();
        actor.number = wire::number(in);
        actor.role = static_cast<Role>(in.u8());
        const auto flags = in.u8();
        if (!actor.number || !sent(actor.role) || flags > 3) throw FormatError("invalid host actor");
        actor.active = flags & 1;
        actor.hidden = flags & 2;
        if (actor.role == Role::Shelf) actor.offer = in.u16();
        if (moves(actor.role)) {
            motion(in, actor);
            if (actor.role == Role::Sheep) {
                actor.contacts = contacts(in);
                continue;
            }
            if (actor.role == Role::Spawn) {
                actor.source = wire::number(in);
                actor.serial = in.u32();
            }
            const auto name = in.bytes(in.u8());
            actor.event.assign(name.begin(), name.end());
            if (actor.event.empty() || actor.event.find_first_of("/\\") != std::string::npos ||
                actor.event.find("..") != std::string::npos || actor.event.find('\0') != std::string::npos)
                throw FormatError("invalid actor event");
            if (actor.role == Role::Spawn && (!actor.serial || actor.serial == UINT32_MAX ||
                world::ActorNumbers::spawn(actor.source, actor.event, actor.serial) != actor.number))
                throw FormatError("invalid spawn number");
            if (actor.role == Role::Spawn && actor.event == funcs::kGrenadeEvent) {
                actor.fuse = real(in, 4);
                if (actor.fuse <= 0) throw FormatError("invalid grenade fuse");
            }
        }
    }
    const size_t end = in.at();
    in.seek(from);
    const Bytes all = in.bytes(end - from);
    out.bytes.assign(all.begin(), all.end());
    return out;
}

void Authority::apply(world::World& game, world::ActorNumbers& ids) const {
    game.result.winner.reset();
    for (size_t i = 0; winner && i < game.matchCars.size(); ++i)
        if (ids.number(game.matchCars[i].get()) == winner) game.result.winner = i;
    for (const auto& from : cars) {
        auto* pack = world::as<world::Pack>(ids.find(from.number));
        if (!pack) continue;
        const auto it = std::ranges::find_if(game.matchCars, [&](const auto& candidate) { return candidate == pack; });
        if (it == game.matchCars.end() || static_cast<size_t>(from.place) >= game.result.standings.size()) continue;
        const auto i = static_cast<size_t>(it - game.matchCars.begin());
        auto& car = *pack;
        auto& row = game.result.standings[i];
        if (game.setup.coins())  // there are never more in the match
            if (auto* purse = dynamic_cast<world::FlagCarrier*>(pack->find("rh_flagHandler", false)); purse && purse->cents() != from.score && from.score >= 0 && from.score <= world::coins::kAtMost)
                purse->takeCents(from.score - purse->cents());
        // Who carries the flags. A flag that lies about is an object of its own
        const auto carries = [&] {
            if (!game.setup.flags() || !from.active || !car.active) return;
            if (auto* carrier = dynamic_cast<world::FlagCarrier*>(pack->find("rh_flagHandler", false)); carrier && carrier->flagsCarried() != from.flags)
                game.completeCorrection([&] { carrier->haveFlags(from.flags); });
        };
        carries();  // before the points: those that are brought in would count twice
        row.score = from.score;
        row.gates = from.gates;
        row.deaths = from.deaths;
        row.place = from.place;
        game.clock.setOut(i, from.out);
        car.returns = from.returns;
        if (car.withdrawn || !car.body || !car.isRoot()) continue;
        // A wreck of the host's is one here too, and it returns when the
        // host's car does. The local clocks can be some steps apart.
        if (from.active != car.active || car.away == from.active)
            game.completeCorrection([&] { car.follow(from.active, from.pose); });
        carries();  // a car that has just returned
        if (!from.active || !car.active) continue;
        move(car, from);
        auto* weapon = held(car);
        if ((weapon ? weapon->common().name : kNone) != from.weapon) {
            // Removal and mounting are deferred. Finish both before looking
            // up the stock or the sender of a shot from this same packet.
            game.completeCorrection([&] {
                if (from.weapon == kNone) car.throwOff(true, false);
                else funcs::equip(car, from.weapon);
            });
            // Attaching settles the whole tree and can round the root turn again.
            move(car, from);
            weapon = held(car);
        }
        if (weapon && weapon->common().name == from.weapon) {
            weapon->next = from.next;
            weapon->restoreAmmo(from.ammo);
        }
    }
    for (unsigned slot = 0; slot < kSlots; ++slot) {
        if (flock & (1u << slot)) continue;
        if (auto* pack = world::as<world::Pack>(ids.find(ids.sheep(slot))); pack && pack->active)
            pack->deactivateNow();
    }
    for (const auto& from : others) {
        if (from.role == Role::Sheep) {
            sheep(game, ids, flock, from);
            continue;
        }
        if (moves(from.role)) create(game, ids, from);
        const auto it = ids.entries().find(from.number);
        if (it == ids.entries().end() || it->second.role != from.role) continue;
        auto* object = it->second.object.get();
        if (auto* gate = world::as<world::Func>(object)) {
            if (gate->switchedOff == from.active) gate->turn(from.active ? world::Func::Switch::On : world::Func::Switch::Off);
        } else if (auto* pack = world::as<world::Pack>(object); pack && pack->body) {
            // A running pickup is a moving trap with a shelf. Finish a change
            // here so the same packet can also correct its pose and speed.
            if (from.role == Role::Trap && pack->isRoot() && pack->active != from.active &&
                pack->find("rh_unlockedWeaponSpawn", false)) {
                if (from.active) pack->restore(from.pose);
                else pack->deactivateNow();
            } else if (pack->isRoot() && pack->shallBeActive != from.active) {
                if (from.active) pack->activate();
                else pack->deactivate();
            }
            if (from.role == Role::Shelf) funcs::setOffer(*pack, from.offer);
            else pack->hidden = from.hidden;
            if (moves(from.role)) move(*pack, from);
            if (from.fuse > 0 && from.active && pack->active && pack->isRoot()) funcs::restoreGrenadeFuse(*pack, from.fuse);
        }
    }
    if (over) {
        game.weaponPoints.clear();
        for (const auto& [picture, points] : weapons) game.weaponPoints.push_back({picture, points});
    }
    // Where the next car comes back hangs on where the last ones did. When the list is full, older ones than its last can be true too
    const auto usedAt = [&](uint32_t ago) { return timeAtStep(game.stepCount() - ago, game.stepLength()); };
    const float known = starts.size() < kStarts ? 0 : usedAt(starts.back().ago);
    for (auto& place : game.startPlaces)
        if (place.used > known) place.used = 0, place.by = world::StartPlace::kNobody;
    for (const auto& [place, ago, by] : starts)
        if (place < game.startPlaces.size()) game.startPlaces[place].used = usedAt(ago), game.startPlaces[place].by = by;
    game.result.over = over;
    game.result.wonAtStep = wonAt;
    game.random.set(random);
}

}  // namespace rerun::online::session
