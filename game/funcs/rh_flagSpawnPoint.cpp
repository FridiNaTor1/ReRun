// A place where flags come from (0x7d350)
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct FlagSpawnPoint : Func, FlagPlace {
    using Func::Func;
    int32_t availability = 0;  // +14: above 10000 it never gets one. 0 on the whole disc

    void load(Fields& f) override {
        f("l0_availabilityValue", availability);
        f("l0_forceStartingSpawn", always);
    }
    void runs(bool on) override {  // 0x7d310
        if (!on) flag = {};
    }
    bool take(Pack& one) override {
        if (flag || availability > 10000) return false;
        flag = &one;
        return true;
    }
    void drop() override {
        flag = {};
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(flag);
    }
};

}  // namespace

RERUN_FUNC(rh_flagSpawnPoint, SharedFunc, FlagSpawnPoint);

}  // namespace rerun::world
