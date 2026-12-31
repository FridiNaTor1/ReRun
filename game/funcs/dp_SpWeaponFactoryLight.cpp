// The sign over the weapon factory in space: one pack with its lights on and one with them off, in turns
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string on, off;  // +34, +3c
    float every = 0;      // +44: seconds
    void load(Fields& f) override { f("m1_onLight", on), f("m1_offLight", off), f("m1_delayTime", every); }
};

struct FactoryLight final : Func {
    using Func::Func;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void receive(const Message& message, const Delivery& delivery) override {  // 0x8d230
        if (message.kind == MessageKind::Spawned) world.after(0, {&make, this, 0});
        Func::receive(message, delivery);
    }
    void packActive(bool active) override {  // 0x8cee0
        if (!active) lights_[0] = lights_[1] = {};
    }
    void step() override {  // 0x8d0f0
        if (packInactive || !made_ || !(next_ < world.time())) return;
        light(!lit_);
    }
    void drop() override { lights_[0] = lights_[1] = {}, Func::drop(); }
    void state(StateHash& h) const override { Func::state(h), h.add(made_), h.add(lit_), h.add(next_), h.add(lights_[0]), h.add(lights_[1]); }

private:
    static void make(World& world, Object* object, int) {  // 0x8d120
        auto& self = *static_cast<FactoryLight*>(object);
        if (self.made_) return;
        self.made_ = true;
        for (int i = 0; i < 2; i++) {
            const std::string& batch = i ? self.data().off : self.data().on;
            // Without a name the second is the first one once more, which then hangs there twice
            const Ref<Pack> light = batch.empty() ? self.lights_[0] : world.makeBatch(batch);
            if (!light) continue;
            self.lights_[i] = light;
            light->attachLater(*self.frame, self.shared->place);
        }
        self.light(false);
    }
    void light(bool lit) {  // 0x8cff0, 0x8d070
        for (Ref<Pack>& light : lights_) {
            if (!light) return;
            if (light->gone()) {
                light = {};
                return;
            }
        }
        lights_[0]->hidden = !lit, lights_[1]->hidden = lit;
        next_ = world.time() + data().every;
        lit_ = lit;
    }

    bool made_ = false, lit_ = false;  // +14, +15
    float next_ = 0;                   // +18
    Ref<Pack> lights_[2];              // +1c, +20: on, off
};

}  // namespace
RERUN_FUNC(dp_SpWeaponFactoryLight, Shared, FactoryLight);
}  // namespace rerun::world
