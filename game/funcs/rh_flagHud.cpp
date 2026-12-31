// The way to the other cars and the flags, at the edges of a player's screen. Here: what it looks for in the arena.
// view/display draws them. Drawing in the original also makes the note about the last damage on a damaged car that has none
// (0x7f4d3). That note names nobody, which is the same as none for all who read it, so it is not made here.
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_grid.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> killed, stunned, flag, carArrow, star;  // +34, +3c, +44, +4c, +74
    std::array<Ref<Object>, 4> flags;                   // +54 to +6c
    void load(Fields& f) override {
        f("l1_killedSprite", killed);
        f("l1_stunnedSprite", stunned);
        f("l1_flagSprite", flag);
        f("l1_carArrowSprite", carArrow);
        f("l1_flagSprite1", flags[0]);
        f("l1_flagSprite2", flags[1]);
        f("l1_flagSprite3", flags[2]);
        f("l1_flagSprite4", flags[3]);
        f("l1_starSprite", star);
    }
};

struct FlagHud : Func {
    using Func::Func;
    Ref<Func> frags, race, spawner;  // +18, +1c, +20
    std::vector<Ref<Pack>> cars;     // +24: those of the start; later ones have no sign
    bool ready = false;              // +28

    // 0x7f9f0
    void runs(bool on) override {
        if (!on) return leave();
        ready = false;
        world.after(0, {[](World&, Object* self, int) { static_cast<FlagHud&>(*self).look(); }, this, 0});
    }
    // 0x7ef80
    void look() {
        cars = startingCars(world);  // HD 0x35aa0c
        switch (world.setup.mode) {
            case pita::GameMode::Smacks: frags = pack()->find("rh_fragController", false); break;
            case pita::GameMode::Race: race = findInWorld(world, "race_rookie"); break;
            case pita::GameMode::Flags: spawner = findInWorld(world, "rh_flagSpawnController"); break;
        }
        ready = true;
    }
    void leave() { frags = {}, race = {}, spawner = {}, cars.clear(); }
    void drop() override {
        leave();
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready);
        h.add(cars);
    }
};

}  // namespace

RERUN_FUNC(rh_flagHud, Shared, FlagHud);

}  // namespace rerun::world
