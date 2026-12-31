#include "world/match_shelves.h"

#include <algorithm>

#include "io/text.h"
#include "pita/arena_poses.h"
#include "world/made_functions.h"
#include "world/match_layout.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Offset {
    int16_t x, y, z;
    uint8_t round;
    bool personal;
    uint32_t xboxTurn = 0, hdTurn = 1355776;  // upright on the respective shelves
};

struct Shelves {
    std::span<const Offset> changes;
    size_t xbox, hd;
};

struct Layout {
    uint32_t arena;
    std::span<const Shelves, pita::kGameModes> modes;
};

#include "world/shelf_changes.inc"

// The space shelf also grows taller and wider. The twelve
// corners retain their order, in the local axes of the shelf.
void spaceShelf(Pack& pack, bool later, bool ps2) {
    constexpr int changes[][2] = {{-2, 11}, {2, 11}, {10, -4}, {9, -7}, {-9, -7}, {-11, -4},
                                  {-10, -4}, {-2, 10}, {2, 10}, {10, -4}, {8, -7}, {-8, -7}};
    auto shapes = pack.body->body->shapes;
    if (shapes.size() != 1 || shapes[0].points.size() != std::size(changes)) return;
    for (size_t i = 0; i < std::size(changes); ++i) {
        auto& v = shapes[0].points[i];
        const double scale = (later ? 1.0 : -1.0) / 32;
        v[later ? 0 : 1] += changes[i][0] * scale;
        v[later ? 1 : 2] += changes[i][1] * scale;
        v[later ? 2 : 0] += (i < 6 ? (ps2 ? 100 : 99) : -16) * scale;
    }
    pack.world.space->reshape(*pack.root().body, std::move(shapes));
}

// In space the original's shelves float: two signals in turn lead them from 2 below their place to 7 above it and back
void floating(World& world, Pack& shelf) {
    const auto signal = [&](float from, float to, float seconds, float latest, bool byItself) {
        return functionFor(world, "jh_SmartSignal", {
            {"m1_signalId", 0, 0}, {"m1_flat", 0, false}, {"m1_linear", 0, false}, {"m1_sinusoidal", 0, true}, {"m1_parabolic", 0, false},
            {"m1_stairStep", 0, false}, {"m1_start", 0, from}, {"m1_stop", 0, to}, {"m1_step", 0, 0.0f}, {"m1_time", 0, seconds},
            {"m1_offset", 0, latest}, {"m1_autoStop", 0, true}, {"m1_loop", 0, false}, {"m1_reverse", 0, false},
            {"m1_startImmediately", 0, byItself}, {"m1_startMsgs", 0, pita::References{}}, {"m1_stopMsgs", 0, pita::References{}},
            {"m1_loopMsgs", 0, pita::References{}}});
    };
    const Ref<Command> sink = new Command(world), rise = new Command(world);
    const auto add = [&](const Ref<SharedFunc>& shared, const Ref<Command>& atEnd) -> Func* {
        shared->stepList = 1;
        return &addFunction(shelf, shared, {{"m0_startMsgs", 0, pita::References{}}, {"m0_stopMsgs", 0, pita::References{0}}, {"m0_loopMsgs", 0, pita::References{}}}, {atEnd});
    };
    sink->target = add(signal(7, -2, 3, 0, false), rise);
    rise->target = add(signal(-2, 7, 1.5f, 1, true), sink);
    std::ranges::rotate(shelf.funcs, shelf.funcs.end() - 2);  // before the function that hands out the weapons, as in the original
}

// The later Transylvania cabinet keeps six corners at each end.
// Restore the intermediate bevel at 53 grid units up the post.
void castleShelf(Pack& pack, bool later) {
    auto shape = pack.body->body->shapes.at(0);
    const auto old = shape.points;
    if (old.size() != (later ? 24u : 12u)) return;
    shape.points.clear();
    shape.radius = later ? 0.375 : 0.25;
    if (later) {
        for (int i : {13, 22, 20, 18, 16, 14, 2, 11, 10, 7, 6, 3}) shape.points.push_back(old[i]);
    } else {
        constexpr int from[] = {7, 6, 6, 11, 11, 10, 10, 9, 9, 8, 8, 7, 7, 0, 5, 6, 4, 11, 3, 10, 2, 9, 1, 8};
        constexpr physics::V3 offset[] = {
            {-29, -48, 0}, {5, 11, 0}, {}, {}, {56, -1, 0}, {-12, -1, 0}, {}, {},
            {-34, 61, 0}, {13, -21, 0}, {}, {}, {0, 3, 53}, {}, {}, {-2, -2, 53},
            {}, {-2, -2, 53}, {}, {2, -2, 53}, {}, {2, -1, 53}, {}, {0, 3, 53},
        };
        for (size_t i = 0; i < std::size(from); ++i)
            shape.points.push_back(old[from[i]] + physics::V3{offset[i].z, offset[i].x, offset[i].y} * 0.03125);
    }
    pack.world.space->reshape(*pack.root().body, {shape});
}

void arrange(World& world, const pita::Level& file, const Shelves& shelves, bool ps2) {
    auto& roots = world.level->packs;
    std::vector<Ref<Pack>> items;
    for (const auto& pack : roots)
        if (pack->kind() == 8 && lowerText(pack->shared->name()).starts_with("dwweaponfactory")) items.push_back(pack);
    const bool later = world.setup.rules.overdrive();
    if (items.empty() || items.size() != (later ? shelves.xbox : shelves.hd)) return;
    const auto count = later ? shelves.hd : shelves.xbox;
    const auto last = items.back()->body->place.position;
    if (!later) {
        // The health shelves are absent under the original rules.
        std::erase_if(roots, [](const Ref<Pack>& pack) {
            const auto name = lowerText(pack->shared->name());
            return pack->kind() == 8 && (name.ends_with("healths") || name.ends_with("healthl")) &&
                   pack->find("rh_unlockedWeaponSpawn", false);
        });
    }
    for (size_t i = count; i < items.size(); ++i) std::erase(roots, items[i]);
    for (size_t i = 0; i < count; ++i) {
        const auto& change = shelves.changes[i];
        const bool add = i >= items.size();
        auto item = add ? extraInstance(world, file, items.front()->shared->data) : items[i];
        auto at = add ? last : item->body->place.position;
        if (ps2)
            for (int k = 0; k < 3; ++k)
                if (change.round & (1u << k)) at[k] -= 0.03125;
        const double unit = later ? 0.03125 : -0.03125;
        at += physics::V3{change.x * unit, change.y * unit, change.z * unit};
        // The later exporter uses (z,x,y) for the same local point.
        const physics::Q4 target(pita::arenaTurn(later ? change.hdTurn : change.xboxTurn, later));
        const double axis = later ? 0.5 : -0.5;
        item->setPlace({at, multiply(target, {0.5, axis, axis, axis})}, false);
        if (sameText(item->shared->name(), "dwWeaponFactorySP")) {
            spaceShelf(*item, later, ps2);
            if (!later) floating(world, *item);
        }
        if (sameText(item->shared->name(), "dwWeaponFactoryTR")) castleShelf(*item, later);
        setPersonalShelf(*item, !later && change.personal);
        if (add) roots.push_back(item);
    }
}

}  // namespace

void matchShelves(World& world, const pita::Level& file, uint32_t arena, bool ps2) {
    for (const auto& layout : kLayouts)
        if (arena == layout.arena) return arrange(world, file, layout.modes[static_cast<size_t>(world.setup.mode)], ps2);
}

}  // namespace rerun::world
