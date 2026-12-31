// The arrow to the next gate of a race, or with four flags (Overdrive: with any) to where they must go.
// The original draws it as a pack of the world that is never active, one for each of four players.
#include <array>

#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string batch;            // +34
    float x = 0, y = 0;           // +3c, +40: on a screen of 640 x 480
    physics::V3 scale;            // +44
    bool applyScale = false;      // +50
    void load(Fields& f) override {
        f("l1_pointerBatch", batch);
        f("l1_posX", x);
        f("l1_posY", y);
        f("l1_pointerScale", scale);
        f("l1_applyScale", applyScale);
    }
};

struct HudPointer : Func {
    using Func::Func;
    Weak<Func> race;                   // +14
    physics::V3 goal;                  // +18
    std::array<Ref<Pack>, 4> arrows;   // +30, +40, +50, +60. The four of the original: they take four numbers of packs, more players draw the first

    // 0x7cd00
    void runs(bool on) override {
        if (!on) {
            arrows.fill({});
            return;
        }
        const auto& s = static_cast<const Shared&>(*shared);
        if (s.batch.empty()) return;
        for (Ref<Pack>& arrow : arrows) arrow = world.makeBatch(s.batch);
        if (arrows[0]) world.after(0, {[](World&, Object* self, int) { static_cast<HudPointer&>(*self).look(); }, this, 0});
    }
    // 0x7cba0
    void look() {
        if (world.setup.coins()) return sendSwitch(*this, 0);
        if (world.setup.mode == pita::GameMode::Race) {
            if (Func* found = findInWorld(world, "race_rookie")) race = found;
        } else if (world.setup.flags()) {
            for (const Ref<Pack>& pack : world.active)
                for (const Ref<Func>& func : pack->funcs)
                    if (const auto* sensor = dynamic_cast<const FlagGoal*>(func.get()); sensor && sensor->endsTheLevel()) {
                        goal = func->worldPoint();
                        return;
                    }
            sendSwitch(*this, 0);
        }
    }

    // What 0x7c760 points at
    void show(Picture& picture) const override {
        if (!arrows[0]) return;
        const auto* gates = dynamic_cast<const GateKeeper*>(race.get());
        for (size_t i = 0; i < world.players.size(); i++) {
            const Pack& car = *world.players[i].car;
            if (!car.active) continue;
            SeenPointer seen;
            seen.player = static_cast<uint32_t>(i);
            seen.arrow = &arrows[i < arrows.size() ? i : 0]->shared->data;
            if (world.setup.mode == pita::GameMode::Race) {
                // Without the race the original asks the car's rtf_state_race (0x1bdef0), which belongs to the computer's drivers
                if (!gates || gates->raceDecided()) continue;
                const Func* gate = gates->nextGate(car, 1);
                if (!gate) continue;
                seen.goal = gate->worldPoint(), seen.what = gate->id;
            } else if (world.setup.flags()) {
                const auto* carrier = dynamic_cast<const FlagCarrier*>(car.find("rh_flagHandler", false));
                if (!carrier || carrier->flagsCarried() < (world.setup.rules.overdrive() ? 1 : 4)) continue;
                seen.goal = goal;
            } else {
                continue;
            }
            picture.pointers.push_back(seen);
        }
    }

    void drop() override {
        arrows.fill({});
        race = {};
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(goal);
    }
};

}  // namespace

RERUN_FUNC(rh_hudPointer, Shared, HudPointer);

}  // namespace rerun::world
