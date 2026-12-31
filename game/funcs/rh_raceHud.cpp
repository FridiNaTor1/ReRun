// Score and place on a player's screen. Here: what it looks for in the arena. view/display draws them.
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float x = 0, y = 0;  // +34, +38
    Ref<Object> arrow, race, smack, winner, number, flagStatus, disc, line, emptyView, slash;  // +3c to +84
    Ref<Object> points0, points1, points2, smackRank, raceGate, raceRank;                      // sounds, +8c to +b4
    void load(Fields& f) override {
        f("l1_standingX", x);
        f("l1_standingY", y);
        f("arrowSprite", arrow);
        f("raceSprite", race);
        f("smackSprite", smack);
        f("winnerSprite", winner);
        f("numberSprite", number);
        f("flagStatusSprite", flagStatus);
        f("discSprite", disc);
        f("lineSprite", line);
        f("emptyViewSprite", emptyView);
        f("slashSprite", slash);
        f("smackPoints0Sound", points0);
        f("smackPoints1Sound", points1);
        f("smackPoints2Sound", points2);
        f("smackRankSound", smackRank);
        f("raceGateSound", raceGate);
        f("raceRankSound", raceRank);
    }
};

struct RaceHud : Func {
    using Func::Func;
    Ref<Func> race, frags;  // +74, +78

    // 0x7a500
    void runs(bool on) override {
        if (on) world.after(0, {[](World&, Object* self, int) { static_cast<RaceHud&>(*self).look(); }, this, 0});
        else race = {}, frags = {};
    }
    // 0x7a460
    void look() {
        if (world.setup.mode == pita::GameMode::Race) race = findInWorld(world, "race_rookie");
        else if (world.setup.mode == pita::GameMode::Smacks) frags = pack()->find("rh_fragController", false);
    }
    void drop() override {
        race = {}, frags = {};
        Func::drop();
    }
};

}  // namespace

RERUN_FUNC(rh_raceHud, Shared, RaceHud);

}  // namespace rerun::world
