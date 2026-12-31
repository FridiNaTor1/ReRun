// Sends messages when something runs into its pack hard enough.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    MessageList messages;             // +34
    float speed = 0;                  // +3c: it must be faster than that
    float ignoreSeconds = 0;          // +40: the two do not touch for so long afterwards
    bool signals = false;             // +44: signal 1 of the pack is 1.5 while it is off, else 0
    bool onlyCars = false;            // +45
    bool othersPassThrough = false;   // +46: with onlyCars, what is no car does not touch at all
    std::string needs;                // +48: a class that the other pack, or what hangs on it, must have among its functions
    bool onlySpecialShapes = false;   // +4c: only with shapes of the kind 4 of its own
    void load(Fields& f) override {
        f("l1_collision_messages", messages);
        f("speed_threshold", speed);
        f("disable_collisions_time", ignoreSeconds);
        f("do_signal", signals);
        f("only_vehicles", onlyCars);
        f("cancel_collisions_if_not_vehicle", othersPassThrough);
        f("must_have_functional", needs);
        f("only_special_cld_reps", onlySpecialShapes);
    }
};

struct CollisionMessager : Func {
    using Func::Func;
    MessageList messages;    // +14
    float offSeconds = 4;    // +1c: how long it is off after a contact
    std::string other;       // +20: name of a pack
    bool onlyOther = true;   // +24: only that pack counts; else every other one
    bool on = false;         // +25: beside the switch that all functions have
    void load(Fields& f) override {
        f("l0_collision_messages", messages);
        f("disable_time", offSeconds);
        f("collision_pack", other);
        f("only_with_pack", onlyOther);
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on);
    }
    Shared& data() const { return static_cast<Shared&>(*shared); }

    // 0x83ef0
    void packActive(bool) override {
        if (pack()->active) on = true;
    }

    // 0x83fc0
    physics::Answer contact(const physics::Contact& c) override {
        Shared& s = data();
        Pack& hit = *c.other->pack->owner->rootPack();
        if (!on) return physics::Answer::Go;
        if (!other.empty() && (hit.shared->name() == other) != onlyOther) return physics::Answer::Go;
        if (c.speed <= static_cast<double>(s.speed)) return physics::Answer::Go;
        if (s.onlyCars && !(hit.active && hit.kind() == 6)) return s.othersPassThrough ? physics::Answer::Stop : physics::Answer::Go;
        if (s.onlySpecialShapes && c.shape->byte(0x0e) != 4) return physics::Answer::Go;
        if (!s.needs.empty() && !has(hit, s.needs)) return physics::Answer::Go;

        const Delivery delivery = deliveryOf(c);
        world.send(s.messages, c.frame->owner, delivery.from, &delivery);
        world.send(messages, c.frame->owner, delivery.from, &delivery);
        if (s.ignoreSeconds > 0) world.space->ignore(*pack()->body, *hit.body, s.ignoreSeconds);
        if (offSeconds > 0) {
            world.after(offSeconds, {[](World&, Object* func, int) { static_cast<CollisionMessager*>(func)->set(true); }, this, 0});
            set(false);
        }
        if (s.signals) {
            pack()->setSignal(1, 1.5f);
            world.after(offSeconds, {clearSignal, pack(), 0});
        }
        return physics::Answer::Go;
    }

    // The original sends itself a switch message (0x190de0)
    void set(bool to) {
        SetSwitch message(world);
        message.own();
        message.value = to;
        receive(message, {});
    }
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::SetSwitch) {
            const uint8_t value = static_cast<const SetSwitch&>(message).value;
            if (value == 1) {
                on = true;
                if (data().signals) clearSignal(world, pack(), 0);
            } else if (value == 0) {
                on = false;
                if (data().signals) pack()->setSignal(1, 1.5f);
            }
        }
        Func::receive(message, delivery);
    }
    // 0x83ed0
    static void clearSignal(World&, Object* object, int) {
        if (auto* pack = as<Pack>(object); pack && pack->active) pack->setSignal(1, 0);
    }
    // 0x83f10: in the pack itself or in what hangs directly on it
    static bool has(const Pack& pack, std::string_view name) {
        const auto own = [&](const Pack& p) {
            for (const Ref<Func>& func : p.funcs)
                if (func->shared->className() == name) return true;
            return false;
        };
        if (own(pack)) return true;
        for (const Ref<Pack>& child : pack.children)
            if (own(*child)) return true;
        return false;
    }
};

}  // namespace

RERUN_FUNC(collision_messager, Shared, CollisionMessager);

}  // namespace rerun::world
