#pragma once
// Explosions (jh_Explosion) and what makes something explode (jh_Exploder), as others ask for them
#include <vector>

#include "funcs/whose.h"
#include "world/pack.h"
#include "world/world.h"

namespace rerun::funcs {

class Explosion : public world::Func, public Owned {
public:
    using Func::Func;
    struct Shared;

    world::Ref<world::Pack> by;       // +2c
    world::Ref<world::Func> weapon;   // +30; 0x9f790 sets both
    world::Pack* whose() const override { return by.get(); }
    int points() const;               // for a car that it ends
    // What it does to a car that is near enough: it ends, but for the one who made it if that one is immune
    void strike(world::Pack& car);

    void packActive(bool active) override;
    void step() override;
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    physics::Answer contact(const physics::Contact& contact) override;
    void state(world::StateHash& h) const override;
    void drop() override;

private:
    const Shared& data() const;
    void pushAway(world::Pack& pack);
    void hitLater(world::Pack& pack);

    float began_ = 0;                             // +1c
    bool hitGround_ = false;                      // +19
    std::vector<world::Weak<world::Pack>> hit_;   // +14: cars that were pushed, once each
};

class Exploder final : public world::Func, public Owned {
public:
    using Func::Func;
    struct Shared;

    world::Ref<world::Pack> by;       // +20: whose it is; null: its own
    world::Ref<world::Func> weapon;   // +24; 0xd61d0 sets both
    world::Pack* whose() const override { return by.get(); }

    // vtable +20, 0x1055c0. `car`: is hit whatever its distance
    void explode(world::Pack* car = nullptr);
    void thaw();          // 0x105190: whatever held it is over; if it was to go off, it does
    physics::Answer contact(const physics::Contact& c) override;
    bool chains() const;  // goes off when another explosion touches it

    void linksChanged() override;
    void packActive(bool active) override;
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    void state(world::StateHash& h) const override;
    void drop() override;

private:
    const Shared& data() const;

    float sleepsUntil_ = 0;  // +14
    bool frozen_ = false;    // +1c: its pack is held, frozen or hit; it waits until that is over
    bool waits_ = false;     // +1d: and then goes off
    bool changesHands_ = false;  // later +1e: the first driver hit an unclaimed explosive
};

}  // namespace rerun::funcs
