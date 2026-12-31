#pragma once
// The block of ice around what the freeze ray has met
#include <string>

#include "physics/solid.h"
#include "world/pack.h"

namespace rerun::funcs {

class IceCube final : public world::Func {
public:
    using Func::Func;

    struct Shared final : world::SharedFunc {
        using SharedFunc::SharedFunc;
        float force = 0;                           // +34: faster than that, a contact shatters it
        world::Ref<world::Object> shatters, meets;  // +38, +40
        std::string puddles;                       // +48: nothing reads it
        std::array<std::string, 5> shards;         // +50 to +70
        void load(world::Fields&) override;
    };

    // The weapon says these before it hangs the block on
    float melts = 0, lasts = 0;     // +18, +1c: seconds
    physics::Box around;            // +20: what it holds, seen from there
    world::Ref<world::Pack> holds;  // +38

    void loaded() override;
    void packActive(bool active) override;
    void linksChanged() override { begin(); }
    void step() override;  // 0xad9a0
    physics::Answer contact(const physics::Contact& contact) override;
    void drop() override;
    void state(world::StateHash&) const override;

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void hear(const world::Ref<world::Object>& sound);
    void begin();    // 0xadf60, when it hangs on something
    void melt();     // 0xada10
    void leave();    // 0xad980
    void burst();    // its 80 shards
    void shatter();  // 0xae220
    void splinters(const physics::V3& at, const physics::V3& out);  // PS2 0x268650

    bool begun_ = false;             // +14
    bool brittle_ = false;           // +15
    world::Ref<world::Pack> ranInto_;  // +3c: the last car that did
    float splintersNext_ = 0;          // PS2 +3c
};

}  // namespace rerun::funcs
