// Lets nothing touch its pack that is of the wrong kind. No pack of the disc has it
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

constexpr const char* kKinds[] = {"skipMisc", "skipWorld", "skipRoad", "skipDecoration", "skipParticle", "skipGag", "skipCar", "skipVirtual", "skipPower_up", "skipWeapon", "skipNpc"};

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    bool skips[std::size(kKinds)] = {};  // +34, by the kind of the pack
    void load(Fields& f) override {
        for (size_t i = 0; i < std::size(kKinds); i++) f(kKinds[i], skips[i]);
    }
};

struct Filter final : Func {
    using Func::Func;
    physics::Answer contact(const physics::Contact& c) override {  // 0x612a0. The pack itself, not what it hangs on
        const size_t kind = c.other->pack->owner->kind();
        return kind < std::size(kKinds) && static_cast<const Shared&>(*shared).skips[kind] ? physics::Answer::Stop : physics::Answer::Go;
    }
};

}  // namespace

RERUN_FUNC(dwContactFilter, Shared, Filter);

}  // namespace rerun::world
