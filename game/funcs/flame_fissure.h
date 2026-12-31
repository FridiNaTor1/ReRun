#pragma once
// The flames that rise out of a crack in the ground one after the other (jungle). jh_FlameFissure says which one when, each flame is a pack of its own
#include "physics/space.h"
#include "world/message.h"
#include "world/pack.h"
#include "world/world.h"

namespace rerun::funcs {

class FissureFlame final : public world::Func {  // jh_FlameFissureFlame
public:
    using Func::Func;

    struct Shared final : world::SharedFunc {
        using SharedFunc::SharedFunc;
        int32_t score = 0;                      // +34
        std::string cinder;                     // +38
        int32_t sensor = 0;                     // +40
        int32_t signal = 0;                     // +44
        float low = 0, high = 0;                // +48, +4c
        float rises = 0, stays = 0, falls = 0;  // +50, +54, +58: seconds
        float after = 0.25f;                    // +5c: from the word to the flame; no field sets it, 0xcb32f does
        mutable world::MessageList whenRising, whenDown, whenCalled;  // +60, +68, +70
        mutable std::vector<world::Weak<world::Pack>> struck;  // +78: one hit across the whole burst
        void load(world::Fields& f) override;
    };
    enum class Doing : uint32_t { Down = 1, Rises, Stays, Falls };

    world::Weak<world::Func> weapon;  // +18: what the wrecks count for (dwKillCommentary)

    // As soon as the call that starts it is due
    static void callLoud(world::World&, Object* self, int);   // 0xcad80: with the messages for the arena
    static void callQuiet(world::World&, Object* self, int);  // 0xcae00

    void newBurst() { data().struck.clear(); }
    void packActive(bool active) override;  // 0xcafc0
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    physics::Answer contact(const physics::Contact& contact) override;  // 0xcb040
    void step() override;                                               // 0xcaeb0
    void state(world::StateHash&) const override;

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void call(bool loud);
    void go(Doing to);

    bool on_ = false;                // +14
    Doing doing_ = Doing::Down;      // +1c
    float from_ = 0, to_ = 0;        // +20, +24
    float since_ = 0, seconds_ = 0;  // +28, +2c
};

}  // namespace rerun::funcs
