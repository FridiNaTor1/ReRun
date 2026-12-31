// A sound that goes on where this sits, as long as it is switched on.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    Ref<Object> sound;  // +34
    void load(Fields& f) override { sound = as<Resource>(f.reference(0x34)); }  // 0x1d5760: anything else is dropped
    void drop() override {
        sound = {};
        SharedFunc::drop();
    }
};

struct Sound : Func {
    using Func::Func;
    const pita::Object* sound() const {
        const auto* found = static_cast<const Resource*>(static_cast<const Shared&>(*shared).sound.get());
        return found ? &found->data : nullptr;
    }

    // 0x1d5600
    void runs(bool on) override {
        if (on || !sound()) return;
        Heard h{sound()};
        h.loop = id;
        h.ended = true;
        world.hear(*this, h, pack());
    }

    // 0x1d5690
    void step() override {
        if (!sound()) return;
        Heard h{sound(), worldPoint(), worldSpeed().linear};
        h.loop = id;
        world.hear(*this, h, pack());
    }
};

}  // namespace

RERUN_FUNC(rtf_sound, Shared, Sound);

}  // namespace rerun::world
