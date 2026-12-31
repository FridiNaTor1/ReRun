#pragma once
// What a car sinks in: bogs and moats (dp_bog) and the lava rivers (cf_LavaRiver), whose program is the bog's once more with a few lines of its own.
// A car that touches it is held at its surface, then drawn down until it is wrecked or thrown back. Its camera stays above
#include <string>
#include <vector>

#include "world/behaviours.h"

namespace rerun::funcs {

// Later versions: the car flies `share` of `way`, turning, under gravity alone for so long; `falls` is taken off as speed downwards (PS2 0x180db0)
void thrownBack(world::Pack& car, const physics::V3& way, double share, double falls, const physics::V3& turning, double seconds);

class Sinking : public world::Func {
public:
    using Func::Func;

    void runs(bool) override { victims_.clear(); }
    void drop() override { victims_.clear(), Func::drop(); }
    void state(world::StateHash&) const override;

protected:
    struct Victim {
        float sunk = 0, sinks = 0;  // when it is wrecked, and when it begins to go down
        world::Ref<world::Pack> car;
        physics::V3 entered;  // PS2 0x260f00 keeps the horizontal position
    };

    bool holds(const world::Pack& car) const;
    void hold(world::Pack& car, const world::Ref<world::Object>& sound, const physics::V3& at);
    static void warn(world::Pack& car);  // it comes back after 1 s, and its driver sees what has happened
    void play(const world::Ref<world::Object>& sound, const physics::V3& at);
    void blow(const std::string& batch, const physics::V3& at);  // 0x89eb0, 0xb6d70: at the surface

    virtual void afloat(const physics::V3&) {}  // each step before it goes down
    virtual void rises(const physics::V3&) {}
    virtual void goesDown(const physics::V3& at) = 0;
    virtual world::Pack* damager() const { return nullptr; }
    virtual int points() const = 0;

private:
    static void all(world::World& world, world::Object* self, int);  // 0x8a3b0, 0xb72a0
    bool sink(Victim& v);

    std::vector<Victim> victims_;  // +1c
};

}  // namespace rerun::funcs
