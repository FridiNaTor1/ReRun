#pragma once
// Notes on a car that change how it may move
#include "world/note.h"
#include "world/pack.h"

namespace rerun::world {

// 0x28c1c4: it is somewhere where it flies
struct CanFly final : Note {
    bool on = false;  // +c
    void state(StateHash& h) const override { h.add(on); }
};
// 0x28e310: it may jump
struct CanJump final : Note {
    bool on = false;  // +c
    void state(StateHash& h) const override { h.add(on); }
};

// What flies a car about, as a second base of jh_FlightController and jh_Helicopter
struct FlightGear {
    virtual void end() = 0;  // vtable +38, 0xe8d60 and 0xe6160: shrinks and goes
protected:
    ~FlightGear() = default;
};
// 0x10c7e0: all of it that hangs on the pack, but for one
void endFlight(const Pack& pack, const Pack* but = nullptr);

// 0x286cf0: what a car's driver has seen or done, for its face and arms (dw_toon_controller_1); written by many
struct DriverCues final : Note {
    static constexpr uint32_t kHurt = 3;                 // how badly somebody has hurt it: 1, or 2 when nothing is left of it
    static constexpr uint32_t kHasHurt = 0xc;            // and it somebody else, the same two bits higher
    static constexpr uint32_t kHurtByNobody = 0x10;
    static constexpr uint32_t kBrokeSomething = 0x20;
    static constexpr uint32_t kPleased = 0xc0;           // what it has just got: 2 the lead of a race, the win or a flag, 1 the second place or a weapon
    static constexpr uint32_t kPleasedShift = 6;
    static constexpr uint32_t kFellBack = 0x300;         // from which place of a race: 2 the first, 1 the second
    static constexpr uint32_t kFellBackShift = 8;
    static constexpr uint32_t kTook = 0x1000;            // a weapon (0x77c96)
    static constexpr uint32_t kMet = 0x400;              // ran into somebody whom it may go after
    static constexpr uint32_t kHitHard = 0x800;          // into something else, fast
    static constexpr uint32_t kHasPassed = 0x2000, kWasPassed = 0x4000;  // somebody in a race
    static constexpr uint32_t kStateChanged = 0x8000;    // of its car; the figure's own
    static constexpr uint32_t kTookFlag = 0x10000;       // 0x7df78
    static constexpr uint32_t kHelpless = 0x20000, kThreatened = 0x40000;  // by weapons and traps, mostly both; who runs away from `who` as well (dwToonRunner)
    static constexpr uint32_t kTaunts = 0x80000, kHonks = 0x100000;
    static constexpr uint32_t kGreets = 0x200000;        // in the opening, to its camera
    uint32_t bits = 0;  // +c
    Ref<Pack> who;      // +10: in the first two, kMet, kHasPassed, kWasPassed and kGreets
    void state(StateHash& h) const override { h.add(bits), h.add(who); }
};

}  // namespace rerun::world
