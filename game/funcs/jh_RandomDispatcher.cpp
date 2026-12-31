// Sends its messages, or one of them, after a random time; once or again and again.
#include "funcs/arena.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float seconds = 0;     // +34
    float spread = 0;      // +38: up to so much more or less
    MessageList messages;  // +3c
    bool again = false;    // +44
    bool one = false;      // +45: of each list
    void load(Fields& f) override {
        f("m1_time", seconds);
        f("m1_timeOffset", spread);
        f("m1_messages", messages);
        f("m1_continuous", again);
        f("m1_dispatchRandomMsg", one);
    }
};

struct RandomDispatcher final : Func {
    using Func::Func;
    MessageList messages;  // +14
    void load(Fields& f) override { f("m0_messages", messages); }

    void runs(bool on) override {  // 0xfbb10
        if (on) plan();
        else world.forget(this);
    }
    // Command 0 plans it once more, also while it is switched off
    void receive(const Message& message, const Delivery& delivery) override {  // 0xfbad0
        if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) plan();
        Func::receive(message, delivery);
    }

private:
    Shared& data() const { return static_cast<Shared&>(*shared); }

    void plan() {  // 0xfba30
        const double random = world.random.next() * static_cast<double>(6.10370189e-05f) - 1.0;
        const double seconds = random * data().spread + data().seconds;
        world.after(seconds > 0 ? static_cast<float>(seconds) : 0.0f, {[](World&, Object* self, int) { static_cast<RandomDispatcher*>(self)->tell(); }, this, 0});
    }
    void tell() {  // 0xfb7c0. The place that goes along is the frame's, not the function's
        Shared& s = data();
        if (!s.one) {
            if (!s.messages.empty()) world.send(s.messages, this, frame.get());
            if (!messages.empty()) world.send(messages, this, frame.get());
        } else {
            const float random = static_cast<float>(world.random.next() * static_cast<double>(3.05185094e-05f));
            for (const MessageList* list : {&s.messages, &messages}) {
                if (list->empty()) continue;
                // With the highest random number (1 of 32768) and an even count the original picks the word behind the list (0xfb880 on: 1 * count - 0.5
                // rounds to the even count): whatever its memory held there before, so nothing that can be told. The disc's only list for this has
                // three messages, where it cannot happen; here it is the last.
                // PS2 0x2c55c0, HD: the fraction is cut off, so of three the first comes in half of all cases and the last in a sixth
                const auto which = static_cast<size_t>(funcs::whole(world, static_cast<double>(list->size()) * random - 0.5));
                MessageList picked{(*list)[std::min(which, list->size() - 1)]};
                world.send(picked, this, frame.get());
            }
        }
        if (s.again) plan();
    }
};

}  // namespace

RERUN_FUNC(jh_RandomDispatcher, Shared, RandomDispatcher);

}  // namespace rerun::world
