// Sets the car on fire that touches it, with a fire of its own (dp_cinder), and is gone. No pack of the disc has it
#include "funcs/cinder.h"
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string fire;  // +34
    void load(Fields& f) override { f("m1_attachPack", fire); }
};

struct Attacher final : Func {
    using Func::Func;
    physics::Answer contact(const physics::Contact& c) override {  // 0x988d0
        const Ref<Pack> car = c.other->pack->owner->rootPack();
        if (car->kind() != 6) return physics::Answer::Go;
        if (const Ref<Pack> made = world.makeBatch(static_cast<const Shared&>(*shared).fire))
            funcs::ignite(*car, *made, nullptr, nullptr, pointBack(car->root().place(), c.middle), false, 0);
        pack()->rootPack()->setDamage(5);
        return physics::Answer::Stop;
    }
};

}  // namespace

RERUN_FUNC(dp_attachPack, Shared, Attacher);

}  // namespace rerun::world
