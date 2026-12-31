#pragma once
// The seeking missile (jh_SeekingMissile), as its launcher asks for it
#include "world/pack.h"
#include "world/world.h"

namespace rerun::funcs {

class SeekingMissile final : public world::Func {
public:
    using Func::Func;
    struct Shared;

    bool waiting() const { return ready_ && !flies_; }
    void aimAt(world::Pack* target);  // 0xebe40; null: straight ahead
    void fire();                      // 0xebb60

    void packActive(bool active) override;
    void receive(const world::Message& message, const world::Delivery& delivery) override;
    physics::Answer contact(const physics::Contact& contact) override;
    void step() override;
    void state(world::StateHash& h) const override;

private:
    const Shared& data() const;
    void begin();       // 0xebd80
    void loseTarget();  // 0xec400
    void bend();        // 0xebbd0

    bool ready_ = false, flies_ = false, broken_ = false;  // +14, +15, +16
    world::Weak<world::Pack> mark_;                        // +18: what shows whom it is after
    world::Weak<class Exploder> exploder_;                 // +1c
    float touchesFrom_ = 0;                                // +20
    world::Weak<world::Pack> target_;                      // +24
};

}  // namespace rerun::funcs
