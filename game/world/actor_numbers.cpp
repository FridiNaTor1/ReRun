#include "world/actor_numbers.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

#include "funcs/match_parts.h"
#include "funcs/path.h"
#include "io/text.h"
#include "world/match_layout.h"

namespace rerun::world {
namespace {

constexpr ActorNumber kSpawn = ActorNumber{1} << 63;

struct Candidate {
    Object* object;
    physics::V3 point;
};

// Positions in a level have 1/32 resolution. Split ties again along
// the next axis so the two roundings of one row stay in that row.
void order(std::span<Candidate> list, int axis = 0) {
    if (list.size() < 2 || axis == 3) return;
    const auto coordinate = [axis](const Candidate& entry) { return entry.point[axis].value(); };
    std::ranges::stable_sort(list, {}, coordinate);
    while (!list.empty()) {
        size_t end = 1;
        while (end < list.size() && coordinate(list[end]) - coordinate(list[end - 1]) <= 1.0 / 32) ++end;
        order(list.first(end), axis + 1);
        list = list.subspan(end);
    }
}

bool trapClass(std::string_view name) {
    return name == "dwVenusFlyTrap" || name == "jh_Trapdoor" || name == "dp_CarCrusher" || name == "jh_Gator" ||
            name == "jh_Catapult" || name == "jh_SinkingBridge" || name == "jh_Deadfall" || name == "jh_SwingingLog";
}

ActorRole roleOf(Pack& pack) {
    const auto& model = pack.shared->name();
    if (sameText(model, "cfDS2SheepAnim") || sameText(model, "cfSP2SheepAnim") ||
        sameText(model, "dwSheep") || sameText(model, "dwSheepSpace"))
        return ActorRole::Sheep;
    // The running health targets walk and flee. Both discs have the
    // same two local actors when the host enables later content.
    if (pack.kind() == 10 && sameText(model, "dwRunTarget")) return ActorRole::Trap;
    // The island's original running sign follows its own circuit.
    if (pack.kind() == 11 && sameText(model, "jhSP2RunningTarget")) return ActorRole::Trap;
    // The castle's Xbox wheel also listens for a delivery. Only
    // the separate scoring point stands for the crossing.
    if (sameText(model, "cfTR3GenericWinnerCircleANIM")) return ActorRole::Scenery;
    if (sameText(model, "jhPortcullis") || sameText(model, "dwPortcullis")) return ActorRole::Trap;
    if (pack.kind() == 8 && pack.find("rh_unlockedWeaponSpawn", false)) return ActorRole::Shelf;
    if (pack.find("rh_flagSpawnPoint", false)) return ActorRole::FlagPlace;
    if (const auto* goal = dynamic_cast<FlagGoal*>(pack.find("rh_flagSensor", false)); goal && goal->endsTheLevel())
        return ActorRole::FlagGoal;
    for (const auto& func : pack.funcs) {
        const auto name = func->shared->className();
        if (trapClass(name)) return ActorRole::Trap;
        if (name.ends_with("Sensor") || name == "rtf_sensor" || name == "collision_messager") return ActorRole::Sensor;
    }
    return ActorRole::Scenery;
}

std::string commonName(std::string_view model, ActorRole role) {
    if (role == ActorRole::FlagPlace || role == ActorRole::FlagGoal || role == ActorRole::Sheep) return {};
    auto name = lowerText(model);
    if (name == "dwtr3bog") return "cftr3bog";
    if (name == "dwtr3smashingdrawbridge1") return "jhtr3smashingdrawbridge1";
    if (name == "dwtr3teeteringhaycart") return "jhtr3teeteringhaycart";
    if (name == "dwportcullis") return "jhportcullis";
    if (name == "dwtr2khwebhelp7") return "dptr2khwebhelp6";
    if (name == "jhtr1mountaine3") return "dwtr1mountaine0";
    if (name == "dwtr1kgatehouse") return "cftr1kgatehouse";
    if (name == "jhsp3speedramptop1") return "cfsp3speedramptop";
    if (name == "jhsp3speedrampbase2") return "dwsp3speedrampbase1";
    if (name.starts_with("jhsp2ramp") && name.size() == 11 && name.back() == '0') return "cf" + name.substr(2, 8);
    if (name == "srsp1teleportershort") return "cfsp1teleportershort";
    if (name == "jhsp1flosdiner2") return "cfsp1flosdiner2";
    if (name == "jhsp1jumpramp1") return "cfsp1jumpramp0";
    if (name == "jhsp1winnerscircleplatform0") return "cfsp1winnerscircleplatform";
    if (name == "jhds4crane0") return "cfds4crane";
    if (name == "dwds4terrain") return "cfds4terrain";
    if (name == "dwds2tntshack") return "cfds2tntshack";
    if (name == "dwjg3flamefissureflame") return "jhjg3flamefissureflame";
    if (name.starts_with("jhjg3flamefissure") && name.ends_with("race")) return name.substr(0, name.size() - 4);
    if (name == "jhjg3bouncebacksensor3") return "cfjg3bouncebacksensor3";
    if (name == "dwjgfbusha0" || name == "dwjgfbushb0") return "cf" + name.substr(2, name.size() - 3);
    if (name == "dwjgfrockf" || name == "dwjgfrockg" || name == "dwjg3target" || name.starts_with("dwjg3fmossrock"))
        return "cf" + name.substr(2);
    if (name == "dwjg1ropebridge3") return "dwjg1ropebridge0";
    if (name == "jhtr3catapult2") return "cftr3catapult";
    if (name == "dwjg2sinkingbridge1") return "jhjg2sinkingbridge1";
    if (name == "dwjg2terrain") return "cfjg2terrain";
    if (name == "dwjg2water1") return "cfjg2water0";
    return name;
}

StateHash matchKey(const World& world) {
    auto arena = lowerText(world.setup.level);
    if (arena.size() == 12 && arena.ends_with("_arena") &&
        (arena.starts_with("rh_") || arena.starts_with("dw_") || arena.starts_with("cf_")))
        arena.erase(0, 3);
    StateHash match;
    match.add(arena);
    match.add(static_cast<uint8_t>(world.setup.mode));
    match.add(static_cast<uint8_t>(world.setup.rules.set));
    return match;
}

ActorNumber key(StateHash hash, ActorRole role, std::string_view name, uint32_t count, uint32_t occurrence) {
    hash.add(static_cast<uint8_t>(role));
    hash.add(name);
    hash.add(count);
    hash.add(occurrence);
    return hash.value() & ~kSpawn;
}

}  // namespace

ActorNumbers::ActorNumbers(const World& world) : world_(world) {
    if (!world.level || world.ticks() != 0) throw std::logic_error("number actors immediately after starting the match");
    const auto match = matchKey(world);
    for (size_t i = 0; i < world.matchCars.size(); ++i) {
        const auto& standing = world.result.standings.at(i);
        const auto seat = static_cast<uint32_t>(standing.player.value_or(standing.character));
        add(key(match, ActorRole::Car, standing.player ? "seat" : "computer", 1, seat), ActorRole::Car, *world.matchCars[i]);
    }

    std::map<std::pair<ActorRole, std::string>, std::vector<Candidate>> groups;
    for (const auto& pack : world.level->packs) {
        if (pack->kind() == 6 || pack->kind() == 7) continue;
        // SP2 reuses the race names c000 to c008 on its Xbox sheep path.
        const std::string prefix = sameText(pack->shared->name(), "jhSP2SheepPath") ? "sheep:" : "";
        for (const auto& func : pack->funcs) {
            if (auto* gate = as<CheckPoint>(func.get()))
                groups[{ActorRole::Gate, prefix + lowerText(gate->shared->name)}].push_back({gate, gate->worldPoint()});
            if (auto* path = as<Path>(func.get()); path && path->from && path->to) {
                const auto route = lowerText(path->from->shared->name + ">" + path->to->shared->name);
                groups[{ActorRole::Path, prefix + route}].push_back({path, path->from->worldPoint()});
            }
        }
        const auto role = roleOf(*pack);
        groups[{role, commonName(pack->shared->name(), role)}].push_back({pack.get(), pack->body->place.position});
    }
    for (auto& [group, list] : groups) {
        order(list);
        const auto& [role, name] = group;
        // A guest can have fewer sheep and a different local model.
        // Keep the same slots for the overlapping part of the flock.
        const auto count = role == ActorRole::Sheep ? 0u : static_cast<uint32_t>(list.size());
        for (size_t i = 0; i < list.size(); ++i)
            add(key(match, role, name, count, static_cast<uint32_t>(i)), role, *list[i].object);
    }
}

void ActorNumbers::add(ActorNumber key, ActorRole role, Object& object) {
    if (!key || !actors_.emplace(key, Actor{role, &object}).second || !local_.emplace(object.id, key).second)
        throw std::logic_error("duplicate actor number");
}

ActorNumber ActorNumbers::number(const Object* object) const {
    if (!object || &object->world != &world_ || object->gone()) return 0;
    const auto it = local_.find(object->id);
    return it == local_.end() ? 0 : it->second;
}

Object* ActorNumbers::find(ActorNumber key) const {
    const auto it = actors_.find(key);
    return it == actors_.end() ? nullptr : it->second.object.get();
}

ActorNumber ActorNumbers::spawn(ActorNumber source, std::string_view event, uint32_t serial) {
    if (!source || event.empty()) return 0;
    StateHash hash;
    hash.word(source, 8);
    hash.add(lowerText(event));
    hash.add(serial);
    return kSpawn | hash.value();
}

ActorNumber ActorNumbers::sheep(unsigned slot) const {
    return key(matchKey(world_), ActorRole::Sheep, {}, 0, slot);
}

bool ActorNumbers::bindSheep(unsigned slot, Pack& pack) {
    const auto number = sheep(slot);
    if (&pack.world != &world_ || pack.gone() || actors_.contains(number) || local_.contains(pack.id)) return false;
    add(number, ActorRole::Sheep, pack);
    return true;
}

bool ActorNumbers::bind(ActorNumber key, Pack& pack) {
    if (!(key & kSpawn) || &pack.world != &world_ || pack.gone() || actors_.contains(key) || local_.contains(pack.id)) return false;
    add(key, ActorRole::Spawn, pack);
    return true;
}

void ActorNumbers::born(ActorNumber source, std::string event, Pack* pack) {
    event = lowerText(event);
    auto& serial = serials_[{source, event}];
    if (serial == UINT32_MAX) throw std::overflow_error("too many spawns from one actor");
    ++serial;
    if (pack) received(source, event, serial, *pack);
}

bool ActorNumbers::received(ActorNumber source, std::string_view event, uint32_t serial, Pack& pack) {
    if (!serial || serial == UINT32_MAX) return false;
    const auto key = spawn(source, event, serial);
    if (const auto old = actors_.find(key); old != actors_.end() && !old->second.object) actors_.erase(old);
    if (!bind(key, pack)) return false;
    auto& entry = actors_.at(key);
    entry.source = source;
    entry.event = lowerText(event);
    entry.serial = serial;
    auto& high = serials_[{source, entry.event}];
    high = std::max(high, serial);
    return true;
}

Pack* ActorNumbers::restoreTrap(World& game, ActorNumber key, std::string_view event) {
    if (&game != &world_ || !key || (key & kSpawn) || find(key)) return nullptr;
    // Traps live in the arena itself. Only duplicate a self-contained
    // local root. Object references would point outside the copy.
    const auto& file = game.arenaFile();
    const auto name = commonName(event, ActorRole::Trap);
    const auto it = std::ranges::find_if(file.instances, [&](const auto& item) {
        return item.parent == pita::kNothing && commonName(item.pack->name, ActorRole::Trap) == name;
    });
    if (it == file.instances.end()) return nullptr;
    const auto& model = *it->pack;
    const auto& shared = game.sharedPack(model);
    if (!std::ranges::any_of(shared.funcs, [](const auto& f) { return f && trapClass(f->className()); })) return nullptr;
    const auto index = static_cast<size_t>(it - file.instances.begin());
    for (const auto& item : file.instances) if (item.parent == index) return nullptr;
    for (const auto& obj : file.objects) if (obj.instance == index) {
        for (const auto& value : obj.values) {
            if (auto* ref = std::get_if<pita::Reference>(&value.data); ref && ref->index != pita::kNothing) return nullptr;
            if (auto* refs = std::get_if<pita::References>(&value.data); refs && !refs->empty()) return nullptr;
        }
    }
    auto trap = extraInstance(game, file, model);
    if (roleOf(*trap) != ActorRole::Trap) return nullptr;
    discardGone();
    add(key, ActorRole::Trap, *trap);
    game.level->packs.push_back(trap);
    return trap.get();
}

void ActorNumbers::discardGone() {
    // A host number may already refer to a replacement for the lost pack.
    std::erase_if(local_, [&](const auto& entry) {
        const auto* object = find(entry.second);
        return !object || object->id != entry.first;
    });
    std::erase_if(actors_, [](const auto& entry) { return !entry.second.object; });
}

}  // namespace rerun::world
