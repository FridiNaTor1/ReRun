#pragma once
// A piece of wire that throws cars back (jh_WireBridge): what jh_WireBridgeBoundarySpawner sets of it. The fields of its file, +14 to +4c
#include "physics/space.h"

namespace rerun::funcs {

struct WireBridge {
    physics::V3 to, aside;         // +14, +20: where it throws, and up to so far beside that
    float speed = 0;               // +2c: along the ground, when it does not glide
    bool takesCamera = false;      // +30
    physics::V3 cameraAt;          // +34: seen from the wire
    bool glides = false;           // +40: the car follows an arc of its own
    float seconds = 0, height = 0; // +44, +48: of that
    bool atCamera = false;         // +4c: its sounds are where the car's camera is

protected:
    virtual ~WireBridge() = default;
};

}  // namespace rerun::funcs
