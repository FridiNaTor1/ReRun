// Tells who comes into a box about its place, who is in it and who leaves it.
#include <algorithm>
#include <bit>

#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_castle.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float period = 0;           // +34: looks that often; 0: in every step
    V3 half;                    // +38: of the box, along the world's axes
    bool onlyPlayers = false;   // +44
    bool withoutPlayers = false;  // +45
    bool each = false;          // +46: messages for each pack; else for the first that comes and when all are gone
    bool onlyDriven = false;    // +47
    void load(Fields& f) override {
        period = f.number(0x34);
        half = f.vector(0x38);
        onlyPlayers = f.byte(0x44), withoutPlayers = f.byte(0x45), each = f.byte(0x46), onlyDriven = f.byte(0x47);
        if (period <= 0.0625f) period = 0, stepList = 1;  // 0x1d4d10
    }
};

struct Sensor final : Func {
    using Func::Func;
    std::vector<Ref<Pack>> inside;      // +14
    // +18, +19: 19 would keep it from looking; nothing found that sets it
    MessageList enters, leaves, stays;  // +1c, +20, +24

    void load(Fields& f) override {
        enters = f.messages(0x1c);
        leaves = f.messages(0x20);
        stays = f.messages(0x24);
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(static_cast<uint32_t>(inside.size()));
        for (const Ref<Pack>& pack : inside) h.add(pack->id);
    }
    void drop() override {
        Func::drop();
        inside.clear();
    }
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void runs(bool on) override {  // 0x1d5230
        if (on) {
            if (data().period != 0) lookAgain();
            return;
        }
        world.forget(this);
        for (const Ref<Pack>& pack : inside)
            if (pack->body && pack->body->added) tell(leaves, pack.get());
        inside.clear();
    }
    void step() override { look(); }  // 0x1d5340

private:
    void lookAgain() {
        world.after(data().period, {[](World&, Object* self, int) { static_cast<Sensor*>(self)->look(); }, this, 0});
    }
    // vtable +20, +24, +28
    void tell(MessageList& list, const Pack* pack) { send(list, pack ? &pack->root() : nullptr); }

    std::vector<Ref<Pack>> find() const {  // 0x1d4e80
        const Shared& s = data();
        const V3 at = worldPoint();
        const V3 low = at - s.half, high = at + s.half;
        const Pack* own = pack()->rootPack();
        std::vector<Ref<Pack>> found;
        const auto meet = [&](Pack* one) {
            const physics::Extent& e = one->body->extent;
            bool in = true;
            for (size_t i = 0; i < 3; i++) in = in && e.low[i] < high[static_cast<int>(i)] && low[static_cast<int>(i)] < e.high[i];
            if (!in || one == own || (s.onlyPlayers && !one->player) || (s.withoutPlayers && one->player) || (s.onlyDriven && !one->driven)) return;
            found.emplace_back(one);
        };
        // PS2 0x1d8db0: one that looks for drivers finds those that stand still, too
        if (s.onlyDriven && world.setup.rules.overdrive())
            for (const Ref<Pack>& one : world.active) meet(one.get());
        else
            for (const physics::Pack* body : world.space->moving()) meet(body->owner);
        return found;
    }

    void look() {  // 0x1d5030
        if (!acts()) return;
        const auto holds = [](const std::vector<Ref<Pack>>& list, const Ref<Pack>& pack) { return std::find(list.begin(), list.end(), pack) != list.end(); };
        std::vector<Ref<Pack>> now = find();
        if (data().each) {
            for (const Ref<Pack>& pack : inside) tell(holds(now, pack) ? stays : leaves, pack.get());
            for (const Ref<Pack>& pack : now)
                if (!holds(inside, pack)) tell(enters, pack.get());
        } else if (now.empty() != inside.empty()) {
            if (now.empty()) tell(leaves, nullptr);
            else tell(enters, now.front().get());
        } else if (!now.empty()) {
            tell(stays, now.front().get());
        }
        inside = std::move(now);
        if (data().period != 0) lookAgain();
    }
};

}  // namespace

Ref<Message> portcullisSound(const Func& trigger) {
    return dynamic_cast<const Sensor&>(trigger).enters.at(1);
}

void driveSensors(Pack& bridge, Pack& gate, Ref<Message> sound) {
    World& world = bridge.world;
    const auto attach = [&](Pack& pack, V3 at, V3 half) {
        Ref<Shared> data = new Shared(world);
        data->made = findFuncClass("rtf_sensor");
        data->period = 1;
        data->place.position = at;
        data->half = half;
        data->onlyDriven = true;
        Ref<Sensor> sensor = new Sensor(world);
        sensor->shared = data;
        sensor->frame = &pack.root();
        pack.funcs.insert(pack.funcs.begin(), sensor);
        return sensor;
    };
    auto deck = attach(bridge, {0, -16, -4}, {24, 32, 16});
    Ref<Command> toggle = new Command(world);
    toggle->target = bridge.find("jh_smashing_drawbridge", false);
    deck->stays.push_back(toggle);

    auto opening = attach(gate, {-4, -8, 0}, {16, 24, 12});
    const auto move = [&](float to) {
        Ref<SetScalar> set = new SetScalar(world);
        set->target = gate.shared;
        set->value.bits = std::bit_cast<uint32_t>(to);
        return MessageList{set, sound};
    };
    opening->enters = move(1);
    opening->leaves = move(-6);
}

RERUN_FUNC(rtf_sensor, Shared, Sensor);

}  // namespace rerun::world
