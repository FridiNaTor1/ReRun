// Keeps a list of the packs that touch its shapes, sends messages when one comes or goes, and lets cars fly or jump meanwhile.
#include <algorithm>

#include "funcs/arena.h"
#include "funcs/moves.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = -1;       // +34: only shapes of this kind; below 0 all
    bool cars = false;         // +38
    bool world = false;        // +39: packs of kind 1
    float decay = 0;           // +3c: seconds without contact until one counts as gone
    bool passThrough = false;  // +40: the contact does nothing else
    bool canFly = false, canJump = false;  // +41, +42
    MessageList enter, exit, firstEnter, lastExit;  // +44, +4c, +54, +5c
    void load(Fields& f) override {
        f("m1_collisionSensorId", sensor);
        f("m1_cars", cars);
        f("m1_world", world);
        f("m1_decayRate", decay);
        f("m1_cancelCollisions", passThrough);
        f("m1_setCanFly", canFly);
        f("m1_setCanJump", canJump);
        f("m1_enterMsgs", enter);
        f("m1_exitMsgs", exit);
        f("m1_firstEnterMsgs", firstEnter);
        f("m1_lastExitMsgs", lastExit);
    }
};

struct Sensor : Func {
    using Func::Func;
    struct Touch {
        Weak<Pack> pack;
        float time = 0;
    };
    MessageList enter, exit, firstEnter, lastExit;  // +14, +1c, +24, +2c
    std::vector<Touch> inside;   // +34
    std::vector<Touch> touched;  // +38: since the last step
    void load(Fields& f) override {
        f("m0_enterMsgs", enter);
        f("m0_exitMsgs", exit);
        f("m0_firstEnterMsgs", firstEnter);
        f("m0_lastExitMsgs", lastExit);
    }
    void state(StateHash& h) const override {
        Func::state(h);
        for (const auto* list : {&inside, &touched}) {
            h.add(static_cast<uint32_t>(list->size()));
            for (const Touch& t : *list) h.add(t.pack), h.add(t.time);
        }
    }
    Shared& data() const { return static_cast<Shared&>(*shared); }

    // 0xf7ee0
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            touched.clear();
            inside.clear();
        }
        Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {
        const Shared& s = data();
        if (!funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        const auto answer = s.passThrough ? physics::Answer::Ignore : physics::Answer::Go;
        Pack* const other = c.other->pack->owner;
        if (!other->isRoot() || !((s.cars && other->kind() == 6) || (s.world && other->kind() == 1))) return answer;
        if (std::none_of(touched.begin(), touched.end(), [&](const Touch& t) { return t.pack == other; })) touched.push_back({other, world.time()});
        return answer;
    }

    // 0xf77b0
    void step() override {
        const Shared& s = data();
        for (size_t i = inside.size(); i-- > 0;) {
            const Ref<Pack> pack = inside[i].pack.get();
            if (!pack || !pack->active) {
                inside.erase(inside.begin() + static_cast<ptrdiff_t>(i));
                continue;
            }
            const auto again = std::find_if(touched.rbegin(), touched.rend(), [&](const Touch& t) { return t.pack == pack.get(); });
            if (again != touched.rend()) {
                inside[i].time = again->time;
                allow(*pack, true);
                touched.erase(std::next(again).base());
                continue;
            }
            if (static_cast<double>(world.time()) - inside[i].time <= s.decay) continue;
            allow(*pack, false);
            tell(data().exit, exit, *pack, &pack->root());
            if (inside.size() == 1) tell(data().lastExit, lastExit, *pack, &pack->root());
            inside.erase(inside.begin() + static_cast<ptrdiff_t>(i));
        }
        for (size_t i = 0; i < touched.size(); i++) {
            inside.push_back(touched[i]);
            const Ref<Pack> pack = touched[i].pack.get();
            if (!pack) continue;
            allow(*pack, true);
            // The original takes the sender's frame from entry i of all that are inside, not from the new one (0xf7d98)
            const Ref<Pack> from = inside[i].pack.get();
            tell(data().enter, enter, *pack, from ? &from->root() : nullptr);
            if (inside.size() == 1) tell(data().firstEnter, firstEnter, *pack, from ? &from->root() : nullptr);
        }
        touched.clear();
    }

    void allow(Pack& pack, bool on) const {
        if (data().canFly) pack.notes.get<CanFly>().on = on;
        if (data().canJump) pack.notes.get<CanJump>().on = on;
    }
    void tell(MessageList& ofAll, MessageList& own, const Pack& pack, Frame* from) {
        const Delivery delivery{pack.root().place(), pack.root().speed(), nullptr, nullptr};
        world.send(ofAll, this, from, &delivery);
        world.send(own, this, from, &delivery);
    }
};

}  // namespace

RERUN_FUNC(jh_Sensor, Shared, Sensor);

}  // namespace rerun::world
