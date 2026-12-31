#pragma once
// Notes on a pack that say what may happen to it or what it is going through; each one a yes or no. jh_MetadataFlagger gives them to
// things of the arenas, weapons and liquids read them and set some themselves.
#include "world/note.h"

namespace rerun::world {

struct Mark : Note {
    bool on = false;  // +c
    void state(StateHash& h) const override { h.add(on); }
};
struct CanSwim final : Mark {};           // PS2 0x2c1080
struct CanSink final : Mark {};           // 0x28e558
struct CanBurn final : Mark {};           // 0x28d144
struct CanTunnel final : Mark {};         // 0x28e808
struct IsBurning final : Mark {};         // 0x28d15c
struct IsFrozen final : Mark {};          // 0x28aaf8
struct IsFlattened final : Mark {};       // 0x2896f4
struct AllowsTunnellers final : Mark {};  // 0x29f7fc
struct CannotPickUp final : Mark {};      // 0x2896d0, `cannotPickupWeaponsT`
struct CannotPickUpFlags final : Mark {};  // 0x28aad4
struct IsBeingShrunk final : Mark {};     // 0x28e064, `isBeingShrunkT`
struct DoesNotShatter final : Mark {};    // 0x28eeb8
struct OnMagnet final : Mark {};          // 0x28d63c, on a car: jh_GiantMagnetCrane has it
// 0x28e6f4, `doComputeExtentsT`: off, it does not count for the size of what it hangs on (dp_weaponFreezeRay 0xa5720)
struct CountsForSize final : Mark { CountsForSize() { on = true; } };

// 0x28d178, `laserFXInfoT`: a car that the laser hits often enough catches fire
struct LaserHits final : Note {
    int32_t hits = 0;  // +c
    float last = -1;   // +10
    void state(StateHash& h) const override { h.add(hits), h.add(last); }
};

template <typename T>
bool marked(const Notes& notes) {
    const T* mark = notes.find<T>();
    return mark && mark->on;
}

}  // namespace rerun::world
