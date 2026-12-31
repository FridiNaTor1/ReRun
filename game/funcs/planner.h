#pragma once
// Who drives a car (rtf_planner 0x2b2218): whom it is after, its weapons and its mood. Base of rtf_player and rtf_ai.
// Of the original's own things one is not here, because nothing in the program and in no file ever sets it: the team of a pack (piPack +78, never
// anything but 0).
#include <array>
#include <vector>

#include "funcs/car.h"
#include "funcs/marks.h"
#include "funcs/moves.h"
#include "funcs/walker.h"
#include "funcs/weapon.h"
#include "world/note.h"
#include "world/world.h"

namespace rerun::funcs {

// 0x2b34a4, `fairTargetTimeT`: until then it is no target for the computer's cars
struct FairTargetTime final : world::Note {
    float until = 0;  // +c
    void state(world::StateHash& h) const override { h.add(until); }
};
// 0x28873c, `l0PointValueT`: what it has gathered, besides what its kind is worth
struct PointValue final : world::Note {
    float points = 0;  // +c
    void state(world::StateHash& h) const override { h.add(points); }
};

// Of all that hangs together with it
double strengthOf(world::Pack& pack);  // 0x1a8860
double worthOf(world::Pack& pack);     // 0x1a88f0

class Planner : public world::Func, public Aimer {
public:
    explicit Planner(world::World& w) : Func(w) { sought = Sought::Planner; }

    struct Shared : world::SharedFunc {
        using SharedFunc::SharedFunc;
        float competitive = 0;     // +34: how much the points of others count
        float greedy = 0;          // +38: how much things to pick up do
        float confident = 0;       // +3c
        float grudge = 0;          // +40: against who has done something to it
        float loyal = 0;           // +44: to what it is after already
        float aggressive = 0;      // +48
        float nearSighted = 0;     // +4c: how much the way there counts, by 512
        float sight = 0;           // +50 on later discs, maximum gap to the pack's extent
        bool forgets = false;      // +54: grudges pass with time; else each stays until its pack is gone
        bool onlyGrudges = false;  // +55: nobody else is a target
        bool onlyPlayers = false;  // +57
        bool onlyDriven = false;   // +58
        bool onlyCars = false;     // +59
        void load(world::Fields&) override;
    };
    const Shared& nature() const { return static_cast<const Shared&>(*shared); }

    static constexpr size_t kTriggers = 3, kGrudges = 2, kIgnored = 8;

    std::array<bool, kTriggers> triggers{};    // +14: held, for the functions with the slots 2, 3 and 4
    std::array<float, 4> mood{0, 0, 0.25f, 0};  // +18 to +24, up to 1. [2] rises as it drives fast, shoots or flies, [1] as it flies or brakes

    // PS2 +19, +1a. The expression changes which weapons the computer will use.
    uint8_t expression = 0, expressionLeft = 0;
    void laterMood(uint32_t cues, bool sample, double pedals, physics::CarState state, uint8_t& face, uint8_t& left);

    struct Grudge {
        world::Weak<world::Pack> against;  // +2c
        uint8_t left = 0;                  // +28
    };
    std::array<Grudge, kGrudges> grudges;
    struct Ignored {
        uint32_t pack = 0;  // +58: Object::id
        uint8_t left = 0;   // +78
    };
    std::array<Ignored, kIgnored> ignored;

    world::Weak<world::Pack> enemy;      // +34
    world::Weak<world::Pack> prize;      // +38: to be picked up
    world::Weak<world::Pack> hazard;     // +3c: to be driven around
    float enemyScore = 0, prizeScore = 0;  // +40, +44; -1: nobody
    bool superior = false;               // +48: it thinks that it can take on `enemy`
    bool onlyPlayers = false;            // +49
    bool boss = false;                  // +4a: dp_CustomCar sets it for its `isBoss` when the computer drives (0x97440)
    world::Weak<Car> car;                // +50
    world::Weak<Walker> walker;          // what it moves when that is no car; the later versions have both in one place (PS2 +7c)
    std::vector<world::Weak<Weapon>> weapons;       // +54
    std::vector<world::Ref<world::Pack>> possible;  // +80: all that a weapon may aim at
    std::array<world::Ref<world::Pack>, 2> aims;    // +84: for the slots 2 and 3

    world::Pack* targetOf(int weapon) const override;
    void pull(size_t trigger, bool on);                  // 0x1ad730
    void chooseTargets();                                // 0x1c2650
    void feel();                                         // 0x1ad970
    // 0x1bb360: at whom each weapon aims. `shoots`: and pulls the triggers. `faithful`: it rather aims at `enemy`
    void aim(bool shoots, bool faithful);
    void ignore(const world::Pack& pack, uint8_t time);  // 0x1c1da0
    uint8_t blame(world::Pack& pack, uint8_t time);      // 0x1c1f00: how long it had been blamed for before
    bool mayBeTarget(const world::Pack& pack) const;     // 0x1c2180

    void runs(bool on) override;                         // 0x1ae990
    void packActive(bool active) override;
    void linksChanged() override;
    physics::Answer contact(const physics::Contact&) override;  // 0x1adf50
    void receive(const world::Message&, const world::Delivery&) override;
    uint32_t turnOf = id;  // what it does now and then is spread over the steps by it; in the original by its address / 64
    uint32_t turn() const { return world.ticks() + turnOf * 4; }
    void drop() override;
    void state(world::StateHash&) const override;

private:
    void findCar();
    void collectWeapons();  // 0x1ae790
    void timePasses();      // 0x1c2050
};

Planner* plannerOf(world::Pack& pack);  // 0x1adde0: who drives what this belongs to

// 0x1baeb0: throws a car that lies on its roof up so that it lands on its wheels, and takes it from its driver for 2 seconds. Nothing (false) while it
// rises faster than 3. `stops`: and takes its speed from it
bool throwUpright(world::Frame& root, bool stops);

}  // namespace rerun::funcs
