// Lights the whole arena up for a moment, once or again and again
#include <array>

#include "funcs/arena.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::funcs {
namespace {

struct FlasherShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    physics::V3 light;               // +34: blue, green, red
    float seconds = 0, between = 0;  // +40, +44: 0: for ever
    std::array<world::MessageList, 2> unsent;  // +48, +50: the original reads them and never sends them, those of each copy (+14, +1c) neither
    void load(world::Fields& f) override {
        f("m1_ambientLevel", light), f("m1_flashTime", seconds), f("m1_darkTime", between);
        f("m1_flashMessages", unsent[0]), f("m1_unflashMessages", unsent[1]);
    }
};

class Flasher final : public world::Func, public LevelFlasher {
public:
    using Func::Func;

    std::array<world::MessageList, 2> unsent;
    void load(world::Fields& f) override { f("m0_flashMessages", unsent[0]), f("m0_unflashMessages", unsent[1]); }

    void packActive(bool active) override {  // 0x102680
        if (active) {
            world.after(0, {[](world::World&, Object* self, int) {  // 0x1025a0
                                auto& flasher = *static_cast<Flasher*>(self);
                                flasher.ready_ = true, flasher.lit_ = false;
                                if (flasher.acts()) flasher.light(flasher.data().seconds);
                            },
                            this, 0});
        } else if (ready_) {  // 0x102560
            ready_ = false;
            if (lit_) dark(0);
        }
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x102610
        if (message.kind == world::MessageKind::SetSwitch && ready_) {
            const int value = static_cast<const world::SetSwitch&>(message).value;
            if (value == 1) light(data().seconds);
            else if (value == 0 && lit_) dark(0);
        }
        Func::receive(message, delivery);
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(lit_);
    }

    void light(float seconds) override {  // 0x1026f0
        lit_ = true;
        world.flash = data().light;
        if (seconds > 0) world.after(seconds, {[](world::World&, Object* self, int) { static_cast<Flasher*>(self)->dark(static_cast<Flasher*>(self)->data().between); }, this, 0});
    }
    void dark(float seconds) override {  // 0x102750
        lit_ = false;
        world.flash.reset();  // the arena's own, which it has kept (0x2bb254)
        if (seconds > 0) world.after(seconds, {[](world::World&, Object* self, int) { static_cast<Flasher*>(self)->light(static_cast<Flasher*>(self)->data().seconds); }, this, 0});
    }

private:
    const FlasherShared& data() const { return static_cast<const FlasherShared&>(*shared); }

    bool ready_ = false, lit_ = false;  // +24, +25
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_LevelFlasher, rerun::funcs::FlasherShared, rerun::funcs::Flasher);
}
