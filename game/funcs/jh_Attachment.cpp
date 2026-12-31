// Brings a pack with it that hangs on its frame: doors and shutters of a house, what stands on a factory
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string batch;  // +34
    bool automatic = true;  // later versions +3c. Without it: a part of a car
    void load(Fields& f) override {
        f("m1_attachmentPid", batch);
        if (f.has("m1_autoAttach")) f("m1_autoAttach", automatic);
    }
};

struct Attachment : Func {
    using Func::Func;
    void packActive(bool active) override {  // 0x10abe0
        if (!active) return;
        const Ref<Pack> made = funcs::throwBatch(world, static_cast<const Shared&>(*shared).batch, worldPlace(), worldSpeed());
        if (!made) return;
        // PS2 0x319350: such parts are the damage node's of the car, which takes them out of the simulation and only draws them. Dominique's figure on
        // the bonnet, Violet's hatch and hub caps and Sinder's seats do have shapes in the file. With those the car itself would not be asked about a
        // contact there, and a dodge into another car did nothing
        if (!static_cast<const Shared&>(*shared).automatic)
            for (const auto& part : made->body->frames) world.space->reshape(*part, {});
        made->attachLater(*frame, shared->place);
    }
};

}  // namespace
RERUN_FUNC(jh_Attachment, Shared, Attachment);
}  // namespace rerun::world
