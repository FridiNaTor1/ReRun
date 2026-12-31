// Lights that run along a row of lamps (0x8f160): one starts at a given lamp pack, the next lamp is always the nearest one in front of it. Or the
// lights of a ramp, which all go on and off together. Later versions: the lamps themselves shine brighter and dimmer with the beat by their
// signal 1 (PS2 0x2699e0), nothing is hidden, and the lights of a ramp are always on.
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::string onLight, offLight;  // +34, +48
    float seconds = 0;              // +3c
    int32_t lights = 0;             // +40
    bool ramp = false;              // +44
    void load(Fields& f) override {
        f("m1_onLight", onLight), f("m1_onTime", seconds), f("m1_numOnLights", lights), f("m1_isRampPack", ramp), f("m1_offLight", offLight);
    }
};

struct Blinker final : Func {
    using Func::Func;
    struct Light {
        Ref<Pack> pack;       // +40
        size_t at = 0;        // +48: which lamp
        float changes = 0;    // +50
    };
    Ref<Object> first;             // +14
    bool ready = false;            // +1c
    float changes = 0;             // +2c: the ramp's
    bool on = false;               // +30
    std::vector<Ref<Pack>> lamps;  // +3c, in their order
    std::vector<Light> lights;
    std::vector<Ref<Pack>> offs;   // +44: the ramp's lights when they are off
    int32_t quarter = 0;           // PS2 +34: which of four lamps in a row is brightest
    bool byBeat = false;           // the later lamps

    void load(Fields& f) override { f("m0_lightPack", first); }
    void drop() override { first = nullptr, clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready), h.add(changes), h.add(on);
        if (world.setup.rules.overdrive()) h.add(static_cast<uint32_t>(quarter));
        for (const Ref<Pack>& lamp : lamps) h.add(lamp);
        for (const Light& light : lights) h.add(light.pack), h.add(static_cast<uint32_t>(light.at)), h.add(light.changes);
        for (const Ref<Pack>& off : offs) h.add(off);
    }

    void packActive(bool active) override {
        if (!active) clear();
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) world.after(0, {[](World&, Object* self, int) { static_cast<Blinker*>(self)->begin(); }, this, 0});
        Func::receive(message, delivery);
    }

    void step() override {  // 0x8e700
        if (!ready) return;
        if (byBeat) return shine();
        if (data().ramp) {
            if (world.setup.rules.overdrive()) return;
            if (changes < world.time()) blink(!on);
        } else {
            for (Light& light : lights)
                if (light.changes < world.time()) goOn(light);
        }
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    float next() const { return static_cast<float>(static_cast<double>(world.time()) + data().seconds); }
    // `ready` and the lists of the ramp's times stay as they are: a pack that comes back does not begin again
    void clear() { lamps.clear(), offs.clear(), lights.clear(); }

    void begin() {  // 0x8ed00
        if (ready) return;
        if (data().ramp && world.setup.rules.overdrive()) {  // PS2 0x2692c0
            for (const physics::Frame* child : pack()->rootPack()->root().body->children)
                if (const Ref<Pack> lit = world.makeBatch(data().onLight)) lit->setPlace(child->pose), lit->activate();
            turn(Switch::Off);
            ready = true;
            return;
        }
        if (data().ramp) {
            for (const physics::Frame* child : pack()->rootPack()->root().body->children) {
                const Ref<Pack> lit = world.makeBatch(data().onLight), off = world.makeBatch(data().offLight);
                if (!lit || !off) continue;
                lit->setPlace(child->pose), off->setPlace(child->pose);
                lit->activate(), off->activate();
                lights.push_back({lit, 0, 0}), offs.push_back(off);
            }
            blink(false);
            ready = true;
            return;
        }
        auto* lamp = dynamic_cast<Pack*>(first.get());
        if (!lamp) return;
        std::vector<Ref<Pack>> all;
        for (const Ref<Pack>& each : world.active)
            if (each->shared->name() == lamp->shared->name() && std::find(all.begin(), all.end(), each) == all.end()) all.push_back(each);
        while (lamp) {
            lamps.emplace_back(lamp);
            lamp = after(*lamp, all);
        }
        // The Xbox's lamps do not take their light from their pack: the light goes on running along them
        byBeat = world.setup.rules.overdrive() && static_cast<Pack&>(*first).shared->data.layout != pita::Layout::Xbox;
        if (byBeat) {
            ready = true;
            return;
        }
        const size_t apart = lamps.size() / static_cast<size_t>(data().lights);
        for (int32_t i = 0; i < data().lights; i++) {
            const Ref<Pack> light = world.makeBatch(data().onLight);
            if (!light) continue;
            light->setPlace(worldPlace());
            light->activate();
            lights.push_back({light, static_cast<size_t>(i) * apart, next()});
        }
        ready = !lights.empty();
    }

    // 0x8e7a0: of those within 24 the one that is least far ahead, along the lamp's y
    Pack* after(const Pack& lamp, const std::vector<Ref<Pack>>& all) const {
        const physics::Pose place = lamp.root().place();
        const V3 way = physics::axisY(place.turn), at = place.position;
        const f32 past = -(static_cast<double>(way.z) * at.z + static_cast<double>(at.y) * way.y + static_cast<double>(way.x) * at.x);
        f32 best = 1e6;
        Pack* next = nullptr;
        for (const Ref<Pack>& each : all) {
            if (each.get() == &lamp || std::find(lamps.begin(), lamps.end(), each) != lamps.end()) continue;
            const V3 there = each->root().place().position;
            const double x = static_cast<double>(at.x) - there.x, y = static_cast<double>(at.y) - there.y, z = static_cast<double>(at.z) - there.z;
            if (std::sqrt(z * z + y * y + x * x) > 24.0) continue;
            const double ahead = static_cast<double>(there.z) * way.z + static_cast<double>(there.y) * way.y + static_cast<double>(there.x) * way.x + past;
            if (ahead < best && ahead >= 0) best = ahead, next = each.get();
        }
        return next;
    }

    void shine() {  // PS2 0x2699e0
        const f32 halves = world.beat.count() * 2.0f;
        const int32_t now = static_cast<int32_t>(halves < 0 ? halves - 1.0 : static_cast<double>(halves)) & 3;
        if (now == std::exchange(quarter, now)) return;
        for (size_t i = 0; i < lamps.size(); i++) {
            const int32_t behind = (now - static_cast<int32_t>(i)) & 3;
            if (lamps[i]->active) lamps[i]->setSignal(1, behind == 0 ? 1.0f : behind == 1 ? 0.5f : 0.375f);
        }
    }

    // 0x8e500. The lamp that it comes to is hidden and never shown again: where the light has left one, only what it touches is set back
    void goOn(Light& light) {
        const size_t before = std::exchange(light.at, light.at + 1);
        if (light.at > lamps.size() - 1) light.at = 0;
        lamps[before]->standAside(false);
        if (world.setup.rules.overdrive()) lamps[before]->hidden = false;
        Pack& lamp = *lamps[light.at];
        lamp.hidden = true;
        light.pack->hidden = !lamp.active;
        if (lamp.active) light.pack->setPlace(lamp.root().place());
        light.changes = next();
    }

    void blink(bool now) {  // 0x8e6a0, 0x8e640
        for (size_t i = 0; i < lights.size(); i++) {
            Pack &lit = *lights[i].pack, &off = *offs[i];
            if (now) {
                if (lit.active) lit.hidden = false;
                off.hidden = true;
            } else {
                if (lit.active) lit.hidden = true;
                off.hidden = !lit.active;
            }
        }
        changes = next(), on = now;
    }
};

}  // namespace

RERUN_FUNC(dp_lightBlinker, Shared, Blinker);

}  // namespace rerun::world
