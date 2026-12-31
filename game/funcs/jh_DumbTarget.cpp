// Two numbers by which others find a pack.
#include "funcs/arena.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun {
namespace world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
};

struct DumbTarget final : Func {
    using Func::Func;
    int32_t group = 0, number = 0;  // +14, +18
    void load(Fields& f) override {
        f("m0_group", group);
        f("m0_number", number);
    }
};

}  // namespace

RERUN_FUNC(jh_DumbTarget, Shared, DumbTarget);

}  // namespace world

world::Func* funcs::findTarget(const world::World& world, int32_t group, int32_t number) {
    for (const world::Ref<world::Pack>& pack : world.active)
        for (const world::Ref<world::Func>& func : pack->funcs)
            if (const auto* target = dynamic_cast<const world::DumbTarget*>(func.get()))
                if ((group < 0 || target->group == group) && (number < 0 || target->number == number)) return func.get();
    return nullptr;
}

std::vector<world::Pack*> funcs::findTargets(const world::World& world, int32_t group, int32_t number) {
    std::vector<world::Pack*> out;
    for (const world::Ref<world::Pack>& pack : world.active)
        if (const auto* target = dynamic_cast<const world::DumbTarget*>(pack->find("jh_DumbTarget", false)))
            if ((group < 0 || target->group == group) && (number < 0 || target->number == number)) out.push_back(pack.get());
    return out;
}

std::optional<std::pair<int32_t, int32_t>> funcs::targetNumbers(const world::Pack& pack) {
    const auto* target = dynamic_cast<const world::DumbTarget*>(pack.find("jh_DumbTarget", false));
    if (!target) return {};
    return std::pair{target->group, target->number};
}

}  // namespace rerun
