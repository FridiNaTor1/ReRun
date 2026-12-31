// A trapdoor (0xf1370): a command opens it, and it closes again after a while. The angle is a signal of its pack.
#include <limits>

#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;                    // +34
    float opens = 0, closes = 0;           // +38, +3c: seconds
    float open = 0, closed = 0;            // +40, +44: degrees
    float stays = 0;                       // +48
    Ref<Object> openSound, closeSound;     // +4c, +54
    MessageList openMessages, closeMessages;  // +5c, +64
    void load(Fields& f) override {
        f("m1_doorSignalId", signal), f("m1_openTime", opens), f("m1_closeTime", closes), f("m1_openAngle", open), f("m1_closeAngle", closed);
        f("m1_waitTime", stays), f("m1_openSound", openSound), f("m1_closeSound", closeSound), f("m1_openMessages", openMessages), f("m1_closeMessages", closeMessages);
    }
};

struct Trapdoor final : Func {
    using Func::Func;
    enum class Does : uint32_t { Waits = 1, Opens, Stays, Closes };
    MessageList openMessages, closeMessages;  // +14, +1c
    bool on = false;                          // +24
    Does does{};                              // +28
    float angle = 0, to = 0, from = 0;        // +2c, +30, +34
    float since = 0, seconds = 0;             // +38, +3c

    void load(Fields& f) override { f("m0_openMessages", openMessages), f("m0_closeMessages", closeMessages); }
    void drop() override { openMessages.clear(), closeMessages.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(static_cast<uint32_t>(does)), h.add(angle), h.add(to), h.add(from), h.add(since), h.add(seconds);
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            world.after(0, {[](World&, Object* self, int) {  // 0xf1000
                auto& own = *static_cast<Trapdoor*>(self);
                if (own.packInactive) return;
                own.on = true, own.angle = 0;
                own.go(Does::Waits, 0, std::numeric_limits<float>::max());
            }, this, 0});
        } else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0 && does == Does::Waits) {
            auto& s = static_cast<Shared&>(*shared);
            go(Does::Opens, s.open, s.opens);  // 0xf10d0
            play(s.openSound);
            send(openMessages, frame.get()), send(s.openMessages, frame.get());
        }
        Func::receive(message, delivery);
    }

    void step() override {
        if (!on || does == Does{} || does == Does::Waits) return;
        auto& s = static_cast<Shared&>(*shared);
        if (does != Does::Stays) {  // 0xf1020
            const auto part = static_cast<float>((static_cast<double>(world.time()) - since) / seconds);
            const double turn = (static_cast<double>(to) - from) * static_cast<double>(part >= 1 ? 1.0f : part <= 0 ? 0.0f : part) + from;
            angle = static_cast<float>(turn);
            pack()->setSignal(s.signal >= 0 && s.signal <= 3 ? s.signal + 1 : 0, static_cast<float>(turn * static_cast<double>(0.017453292f)));
        }
        if (static_cast<double>(world.time()) - since < seconds) return;
        if (does == Does::Opens) {
            go(Does::Stays, angle, s.stays);  // 0xf0f90
        } else if (does == Does::Stays) {
            go(Does::Closes, s.closed, s.closes);  // 0xf11e0
            play(s.closeSound);
            send(closeMessages, frame.get()), send(s.closeMessages, frame.get());
        } else {
            go(Does::Waits, angle, std::numeric_limits<float>::max());  // 0xf0fc0
        }
    }

private:
    void go(Does what, float where, float time) { does = what, from = angle, to = where, since = world.time(), seconds = time; }
    void play(const Ref<Object>& sound) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
    }
};

}  // namespace

RERUN_FUNC(jh_Trapdoor, Shared, Trapdoor);

}  // namespace rerun::world
