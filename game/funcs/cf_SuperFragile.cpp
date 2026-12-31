// The tops of the stalagmites in DS1 (0xb1fb0): whatever runs into one breaks it.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    bool onlyCars = false;  // +34: the rest just hits it
    void load(Fields& f) override { f("m1_onlyCars", onlyCars); }
};

struct SuperFragile final : Func {
    using Func::Func;
    physics::Answer contact(const physics::Contact& c) override {
        const Pack& other = *c.other->pack->owner->rootPack();
        if (other.kind() != 6 && static_cast<const Shared&>(*shared).onlyCars) return physics::Answer::Go;
        pack()->rootPack()->setDamage(5);
        Func::contact(c);
        return physics::Answer::Stop;
    }
};

}  // namespace

RERUN_FUNC(cf_SuperFragile, Shared, SuperFragile);

}  // namespace rerun::world
