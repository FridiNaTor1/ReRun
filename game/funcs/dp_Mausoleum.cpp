// TR2's mausoleum (0x89400): every few seconds lightning flickers over it, with thunder, and the arena is lit up.
#include <array>
#include <vector>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::array<std::string, 2> bolts;  // +34, +3c
    float seconds = 0, between = 0;    // +4c, +50
    MessageList thunder;               // +54: one of them, and only what it plays
    void load(Fields& f) override {
        std::string cinder;            // +44: nothing reads it
        f("m1_bolt0", bolts[0]), f("m1_bolt1", bolts[1]), f("m1_cinderFX", cinder);
        f("m1_flashTime", seconds), f("m1_flashDelay", between), f("m1_strikeMsgs", thunder);
    }
};

// m0_sheetLightningPack (+14), a pack that would be seen with the bolts: none on the disc, left out
struct Mausoleum final : Func {
    using Func::Func;
    void load(Fields& f) override {
        Ref<Object> sheet;
        f("m0_sheetLightningPack", sheet);
    }
    bool ready = false;             // +1c
    bool strikes = false;           // +1d
    bool seen = false;              // +1e
    float changes = 0;              // +20: when
    size_t which = 0;               // +24
    std::vector<Ref<Pack>> bolts;   // +28: both or none
    Weak<Func> flasher;             // +2c

    void drop() override { bolts.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready), h.add(strikes), h.add(seen), h.add(changes), h.add(static_cast<uint32_t>(which));
        for (const Ref<Pack>& bolt : bolts) h.add(bolt);
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) world.after(0, {[](World&, Object* self, int) { static_cast<Mausoleum*>(self)->begin(); }, this, 0});
        Func::receive(message, delivery);
    }

    void step() override {
        if (!ready || !strikes) return;
        auto* light = dynamic_cast<funcs::LevelFlasher*>(flasher.get());
        if (seen) {
            if (light) light->light(data().seconds);
            if (!bolts.empty()) bolts[which]->hidden = false;
        } else {
            if (light) light->dark(0);
            hide();
        }
        if (changes < world.time()) seen = !seen, changes = next();
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    float next() const { return static_cast<float>(data().seconds * static_cast<double>(0.04f) + world.time()); }
    void hide() {  // 0x892b0
        for (const Ref<Pack>& bolt : bolts) bolt->hidden = true;
    }

    void begin() {  // 0x89890
        if (ready) return;
        ready = true, strikes = false;
        make();
        flasher = pack()->find("jh_LevelFlasher", false);
        world.after(data().between, {strike, this, 0});
    }

    void make() {  // 0x89710
        const Ref<Pack> one = world.makeBatch(data().bolts[0]), two = world.makeBatch(data().bolts[1]);
        if (!one || !two) return;
        bolts = {one, two};
        physics::Pose place = worldPlace();
        const V3 up = physics::axisZ(place.turn);
        place.position = {up.x * 100.0 + place.position.x, up.y * 100.0 + place.position.y, static_cast<double>(place.position.z) + f32(up.z * 100.0)};
        for (const Ref<Pack>& bolt : bolts) bolt->setPlace(place);
        for (const Ref<Pack>& bolt : bolts) bolt->activate();
        hide();
    }

    static void strike(World& world, Object* self, int) {  // 0x894d0
        auto& own = *static_cast<Mausoleum*>(self);
        if (own.packInactive) return;
        own.strikes = true;
        if (!own.bolts.empty()) {
            own.which = world.random.next() & 1;
            physics::Pose place = own.worldPlace();
            for (const auto& [axis, most] : {std::pair{2, 3.14159274f}, std::pair{0, 0.314159274f}, std::pair{1, 0.314159274f}})
                physics::turnAbout(place.turn, axis, f32(funcs::aside(world.random) * static_cast<double>(most)));
            own.bolts[own.which]->setPlace(place);
        }
        own.seen = true;
        own.changes = own.next();
        own.sound();
        world.after(own.data().seconds, {end, self, 0});
    }

    void sound() {  // 0x89330
        const MessageList& all = data().thunder;
        const auto* one = dynamic_cast<const PlaySound*>(all[static_cast<size_t>(world.random.next()) % all.size()].get());
        const auto* what = one ? dynamic_cast<const Resource*>(one->sound.get()) : nullptr;
        if (!what) return;
        const physics::Pose place = worldPlace();
        const V3 up = physics::axisZ(place.turn);
        Heard heard{&what->data, {up.x * 50.0 + place.position.x, up.y * 50.0 + place.position.y, static_cast<double>(place.position.z) + f32(up.z * 50.0)}, {}};
        heard.nearest = 512, heard.farthest = 1024;
        world.hear(*this, heard);
    }

    static void end(World& world, Object* self, int) {  // 0x892e0
        auto& own = *static_cast<Mausoleum*>(self);
        if (own.packInactive) return;
        own.hide();
        own.strikes = false;
        world.after(own.data().between, {strike, self, 0});
    }
};

}  // namespace

RERUN_FUNC(dp_Mausoleum, Shared, Mausoleum);

}  // namespace rerun::world
