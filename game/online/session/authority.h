#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "io/byte_reader.h"
#include "physics/body_data.h"
#include "world/actor_numbers.h"

namespace rerun::world {
class World;
}

namespace rerun::online::session {

// A slice of the host's match after a certain step. No pointers or memory
// offsets travel between worlds. A player stays in the same seat even when
// the host hands that car to the computer.
struct Authority {
    struct Car {
        world::ActorNumber number;
        bool active, out;  // out: it never comes back (world::MatchTime)
        uint8_t flags;     // that it carries, 0 to 4
        uint8_t returns;   // so far: the next start place hangs on it
        physics::Pose pose;
        physics::Motion speed;
        float life;
        uint8_t weapon;
        float next, ammo;
        int score, gates, deaths, place;
    };
    struct Other {
        world::ActorNumber number;
        world::ActorRole role;
        bool active, hidden;
        uint16_t offer;
        world::ActorNumber source;
        uint32_t serial;
        std::string event;
        float fuse = 0;
        std::vector<physics::Shape> contacts;
        physics::Pose pose;
        physics::Motion speed;
        float life;
    };
    uint32_t step, random, wonAt;
    world::ActorNumber winner;
    uint16_t flock;
    bool over;
    struct Start {
        uint8_t place, ago, by;  // ago in steps; by: world::StartPlace::by
    };
    std::vector<Start> starts;  // where cars came back lately, the newest first
    std::vector<Car> cars;
    std::vector<Other> others;
    std::vector<std::pair<std::string, int>> weapons;  // at the end: what each has brought in, by its picture
    std::vector<uint8_t> bytes;  // what was read: a recording keeps it

    static std::vector<uint8_t> send(uint64_t revision, uint32_t step, const world::World& world, const world::ActorNumbers& ids, size_t& cursor, world::ActorNumber& last);
    static Authority read(ByteReader& in);
    void apply(world::World& world, world::ActorNumbers& ids) const;
};

}  // namespace rerun::online::session
