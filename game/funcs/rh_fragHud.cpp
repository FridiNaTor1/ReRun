// A list of smacks that was never finished: it switches itself off as soon as it is on, and draws nothing (0x7ce50).
// No pack of the disc has it.
#include "funcs/match_parts.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float x = 0, y = 0;  // +34, +38
    void load(Fields& f) override {
        f("l1_posX", x);
        f("l1_posY", y);
    }
};

struct FragHud : Func {
    using Func::Func;
    // 0x7d120, 0x7d110
    void runs(bool on) override {
        if (on) world.after(0, {[](World&, Object* self, int) { sendSwitch(static_cast<Func&>(*self), 0); }, this, 0});
    }
};

}  // namespace

RERUN_FUNC(rh_fragHud, Shared, FragHud);

}  // namespace rerun::world
