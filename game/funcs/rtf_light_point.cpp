// A light at a place, of a certain reach. The original's program keeps no list of them any more: what should put it in (0x120500)
// and take it out (0x120510) is empty, and nothing else reads its fields. So it does nothing, and here neither.
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::array<float, 4> colour{1, 1, 1, 1};  // +34
    float reach = 0;                          // +44; its square and inverses follow at +48 to +50
    void load(Fields& f) override {
        for (uint16_t i = 0; i < 4; i++) colour[i] = f.number(static_cast<uint16_t>(0x34 + 4 * i));
        reach = f.number(0x44);
    }
};

struct LightPoint : Func {
    using Func::Func;
};

}  // namespace

RERUN_FUNC(rtf_light_point, Shared, LightPoint);

}  // namespace rerun::world
