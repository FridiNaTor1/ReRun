#pragma once
// Match-local identities for a host and guests with different level files.
// Construct once after World::start and destroy before its World.
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

#include "world/object.h"

namespace rerun::world {

using ActorNumber = uint64_t;  // zero means no such actor
enum class ActorRole : uint8_t { Car, Shelf, FlagPlace, FlagGoal, Gate, Path, Trap, Sensor, Scenery, Spawn, Sheep };

struct Actor {
    ActorRole role;
    Weak<Object> object;  // Gate and Path are functions, all others are packs
    ActorNumber source = 0;
    uint32_t serial = 0;
    std::string event;
};

class ActorNumbers {
public:
    explicit ActorNumbers(const World& world);
    const auto& entries() const { return actors_; }
    ActorNumber number(const Object* object) const;
    Object* find(ActorNumber key) const;

    // Zero-based slots, including sheep missing from a guest's local flock.
    ActorNumber sheep(unsigned slot) const;
    bool bindSheep(unsigned slot, class Pack& pack);

    // The host supplies the event name and a serial per source and event.
    // Keep the serial across despawns. A client can bind its own copy later.
    static ActorNumber spawn(ActorNumber source, std::string_view event, uint32_t serial);
    bool bind(ActorNumber key, class Pack& pack);
    void born(ActorNumber source, std::string event, Pack* pack);
    bool received(ActorNumber source, std::string_view event, uint32_t serial, Pack& pack);
    Pack* restoreTrap(World& game, ActorNumber key, std::string_view event);
    void discardGone();

private:
    const World& world_;
    std::map<ActorNumber, Actor> actors_;
    std::map<uint32_t, ActorNumber> local_;
    std::map<std::pair<ActorNumber, std::string>, uint32_t> serials_;
    void add(ActorNumber key, ActorRole role, Object& object);
};

}  // namespace rerun::world
