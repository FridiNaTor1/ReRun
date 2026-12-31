#pragma once
// jh_ElectricShock (later versions): what hangs on a pack that lightning strikes. Addresses of the HD version
#include "funcs/whose.h"
#include "world/world.h"

namespace rerun::funcs {

class ElectricShock : public world::Func, public Owned {
public:
    using Func::Func;
    // It is struck again, by that weapon
    void goOn(world::Pack* by, world::Object* weapon) {
        by_ = by, weapon_ = weapon;
        last_ = static_cast<float>(static_cast<double>(world.time()) - 0.0078125);
    }
    // Whom it is about to hang on. In the later versions a pack becomes active when it hangs already (2988c4), here just before
    void on(world::Pack& whom) { whom_ = &whom; }
    world::Pack* whose() const override { return by_.get(); }

protected:
    world::Weak<world::Pack> by_;  // `ownerT` of its pack
    world::Weak<world::Object> weapon_;
    world::Weak<world::Pack> whom_;  // +18
    float last_ = 0;                 // +1c
};

}  // namespace rerun::funcs
