#pragma once
// What the match's functions ask of each other. The class that is asked has one of these as a second base; as long as it is not
// here, nobody finds it, and the asking function does what the original does without it.
#include "world/message.h"
#include "world/pack.h"
#include "world/world.h"

namespace rerun::world {

// jh_CameraJitterer: gives a camera one shake
struct Jitterer {
    virtual void jitter(Camera& camera) = 0;  // vtable +28, 0x109f20
protected:
    ~Jitterer() = default;
};
// smoosh_handler: the sound of a trigger that nothing answers
struct MisfireSound {
    float last = 0;  // +14: when it was heard
protected:
    ~MisfireSound() = default;
};
// race_rookie (0x832e0): the race and its gates
struct GateKeeper {
    virtual const Func* nextGate(const Pack& car, int ahead) const = 0;  // vtable +28; the original does nothing with `ahead`
    virtual bool raceDecided() const = 0;                                // +25
    virtual std::vector<const Func*> gates() const = 0;                  // all of them, in the order in which they are driven through
    virtual std::vector<Pack*> order() const = 0;                        // +20: who drives in it, the first one first
protected:
    ~GateKeeper() = default;
};
// rtf_state_race: how a computer's driver goes round in a race. One of the car's own functions
struct RaceDriver {
    virtual void driveTo(Func* gate) = 0;  // 0x1bdfa0: +3c
protected:
    ~RaceDriver() = default;
};
// cf_KillOnHit: cf_FlameJets (0xb7ea0, 0xb7f10) and cf_FlameJetObject (0xb8500, 0xb8530) switch it with their flames
struct Killer {
    virtual void kill(bool on) = 0;  // 0xb2160, 0xb2190
protected:
    ~Killer() = default;
};
// dwFlagActuator
struct Cloth {
    virtual void setSize(float size) = 0;  // +5c: its points are so many times as far from their middle
protected:
    ~Cloth() = default;
};
// dp_CustomCar (0x97250): what a car is made of
struct CarParts {
    virtual void chips(std::vector<std::string>& out) const = 0;  // vtable +38, 0x98200: batches of what is left of it in a woodchipper
protected:
    ~CarParts() = default;
};
// rh_flagHandler (0x80220): the flags on a car
struct FlagCarrier {
    virtual int flagsCarried() const = 0;  // vtable +2c: 0 to 4
    virtual void takeFlag() = 0;           // +20
    virtual void haveFlags(int count) = 0;  // ours: the host's word; no flag comes out of it or goes into it
    // +24: one goes to somebody else, or it is thrown away or dropped where it is; the new flag, null when somebody has got it
    virtual Pack* loseFlag(FlagCarrier* to, bool thrown) = 0;
    virtual int cents() const = 0;          // PS2 +30: 52 Pickup, all that it has collected
    virtual void takeCents(int value) = 0;  // +2c
    bool delivers = false;  // PS2 +1c: its flags win the match, nobody is told that it loses them
protected:
    ~FlagCarrier() = default;
};
// In SP2 the original flag course uses a four-flag door and carriers on the UFOs.
void ufoFlags(Pack& ufo, const Pack& sheep);
void blastDoorSensor(Pack& trigger, Func& door);
void flagHit(Pack& car, float before, int points);  // PS2 0x1f81e0, on a surviving hit
void coinHit(Pack& car, int points);                // the same in 52 Pickup by the original's rules

// rh_flagSpawnController (0x70fa0): where flags come from
struct FlagSpawner {
    std::vector<Weak<Pack>> flags;  // +1c: that nobody has
    // 0x71310: all around, from a place on; the last one
    // Overdrive: the first one flies to whoever has hurt `loser`
    virtual Pack* throwAround(int count, const physics::Pose& from, Pack* loser = nullptr) = 0;
    // 0x71060: at the arena's places, by chance, or one after the other at `at`. The last one; null also when a flag is no flag
    virtual Pack* spawn(int count, const physics::Pose* at = nullptr, const physics::Motion& speed = {}) = 0;
    virtual void taken(Pack& flag) = 0;      // 0x71740
    // 0x6ffb0: tells everybody that somebody has four of them, or no longer. Overdrive: as many as he needs to win
    virtual void fourFlags(bool lost) = 0;
    virtual void throwCoins(int cents, Pack& loser, const physics::V3& from) = 0;  // PS2 0x200050
protected:
    ~FlagSpawner() = default;
};
// rh_flagSpawnPoint (0x7d350)
struct FlagPlace {
    Weak<Pack> flag;       // +1c: the last one that came from here; there is no other as long as it lies about
    bool always = false;   // l0_forceStartingSpawn: has one at the start in any case
    virtual bool take(Pack& flag) = 0;  // 0x7d2b0
protected:
    ~FlagPlace() = default;
};
// rh_flagRunner (0x7db50): a flag that lies or runs about
struct LooseFlag {
    Weak<Func> spawner;  // +1c
    Weak<Pack> thrower;  // PS2 +24: takes it only 5 seconds later
    bool hangs = false;  // a coin of the start stays in the air where it is (PS2 0x18f150)
    int32_t cents = 0;   // l1_coinValue of the later versions: 1, 5 or 10; 0 for a flag
    virtual void thrown(const physics::V3& from) = 0;  // 0x71280: its sound
    virtual bool flies() const = 0;                    // Overdrive: into somebody's hands
    virtual float liesFor() const = 0;                 // seconds
protected:
    ~LooseFlag() = default;
};
void removeCircle(Level& level);
// jh_Sheep and jh_PathFollower move a whole body themselves. When it is a later walker's, its rtf_biped only moves the limbs
struct Herded {
    virtual bool stands() const = 0;       // on the ground, and nobody has thrown it
    virtual physics::V3 ground() const = 0;  // which way that looks
protected:
    ~Herded() = default;
};
void giveFlagOrders(Level& level);  // the later versions keep the order on the screen pack

// rh_flagSensor (0x7d740): one of them is where four flags must go
struct FlagGoal {
    virtual bool endsTheLevel() const = 0;  // l0_endLevelOnEnough, +1c
protected:
    ~FlagGoal() = default;
};

// rh_winController (0x74fa0)
struct WinController {
    virtual void won(pita::GameMode mode, Pack& car) = 0;  // vtable +20
    virtual void almostWonRace() = 0;                      // 0x82ad5: its sound, once in a match
    // For the winner's scene, from when the match stands still (0x73e60). The original draws it over the last player's camera, on the whole screen
    struct Scene {
        Ref<Pack> winner;  // +2c
        Ref<Pack> shown;   // +30: the car, or its driver when it is wrecked and he flies about; null before
        physics::V3 away;  // +50: from the camera to it, on the ground, sqrt 2 long; its height is -1
    };
    Scene scene;
    // The same for any car, seen from this player's camera or from the last one's
    virtual Scene around(Pack& car, std::optional<size_t> from = {}) const = 0;
    int32_t theme = 0;  // +14, `l0_ThemeNumber`: 0 desert, 1 jungle, 2 Transylvania, 3 space
protected:
    ~WinController() = default;
};
WinController* findWinController(const World& world);  // 0x73e20

// Overdrive's Flag Rally counts points: n flags brought in at once are n (n + 1) / 2
constexpr int pointsForFlags(int flags) { return flags * (flags + 1) / 2; }

// 0x19e9b0: a computer's car that is behind gets a stronger engine, one that is ahead a weaker one. The original does it to players too when
// `b_allow_player_to_cheat` is on, which nothing on the disc does
void setBalance(Pack& car, float factor);

// 0x190de0: as if it got rtm_set_switch
inline void sendSwitch(Func& func, uint8_t value) {
    const Ref<SetSwitch> message = new SetSwitch(func.world);
    message->value = value;
    func.receive(*message, {});
}
// 0x17f1d0: to all functions with that slot, of the pack and of what hangs on it
inline void switchSlot(Pack& pack, uint8_t slot, bool on) {
    std::vector<Pack*> all;
    pack.allPacks(all);
    const std::vector<Ref<Pack>> packs(all.begin(), all.end());
    for (const Ref<Pack>& each : packs) {
        const std::vector<Ref<Func>> funcs = each->funcs;
        for (const Ref<Func>& func : funcs)
            if (func->slot == slot) sendSwitch(*func, on);
    }
}
// The first active pack that has the function itself (0x190f10 in the loops at 0x7a460 and 0x7ef80)
inline Func* findInWorld(const World& world, std::string_view behaviour) {
    for (const Ref<Pack>& pack : world.active)
        if (Func* found = pack->find(behaviour, false)) return found;
    return nullptr;
}

// dwKillCommentary: what is said on a kill
struct KillComments {
    // vtable +38, 0x5c070: numbers of its texts, 0 for the ones that it has itself; mixes them with random numbers
    virtual void setTexts(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth) = 0;
protected:
    ~KillComments() = default;
};

}  // namespace rerun::world
