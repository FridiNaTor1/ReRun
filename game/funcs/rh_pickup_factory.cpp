// Puts one thing after another where it stands: the next comes when the last has gone. No pack of the disc has it
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float wait = 12;             // +34: seconds
    std::string batches[8];      // +38
    bool random = true;          // +78
    void load(Fields& f) override {
        static constexpr const char* kNames[] = {"pid_0", "pid_1", "pid_2", "pid_3", "pid_4", "pid_5", "pid_6", "pid_7"};
        f("respawn_delay", wait), f("random_order", random);
        for (size_t i = 0; i < std::size(kNames); i++) f(kNames[i], batches[i]);
    }
};

class Factory final : public Func {
public:
    using Func::Func;

    void runs(bool on) override {  // 0x7aa60
        const Shared& s = data();
        if (on) {
            // The original means to leave out the empty names, but compares addresses of two different "" (0x7aa8e): so they stay, and in their turn nothing comes
            list_.assign(std::begin(s.batches), std::end(s.batches));
            if (s.random) next();
            else at_ = 0;
            look();
        } else {
            world.forget(this, again);
            list_.clear();
        }
        Func::runs(on);
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0x7a940
        if (message.kind == MessageKind::SetSwitch && static_cast<const SetSwitch&>(message).value == 3) {
            if (there_ && there_->active) there_->deactivate();
            there_ = nullptr;
            world.forget(this, again);
            look();
        }
        Func::receive(message, delivery);
    }
    void drop() override { there_ = nullptr, Func::drop(); }
    void state(StateHash& h) const override { Func::state(h), h.add(at_), h.add(there_); }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    static void again(World&, Object* self, int) { static_cast<Factory*>(self)->look(); }

    void next() {  // 0x7a750. At random never the last of the list; the original divides by nothing when there is just one
        const auto n = static_cast<uint32_t>(list_.size());
        if (data().random) at_ = n > 1 ? world.random.below(n - 1) : 0;
        else if (n) at_ = (at_ + 1) % n;
    }
    void look() {  // 0x7a860: seldom, not in each step
        if (!acts()) return;
        if (!there_) {
            if (at_ < list_.size() && (there_ = world.makeBatch(list_[at_]))) there_->setPlace(worldPlace()), there_->activate();
            next();
        } else if (!there_->active) {
            there_ = nullptr;
        }
        world.after(data().wait, {again, this, 0});
    }

    std::vector<std::string> list_;  // +14
    uint32_t at_ = 0;                // +18
    Ref<Pack> there_;                // +1c
};

}  // namespace

RERUN_FUNC(rh_pickup_factory, Shared, Factory);

}  // namespace rerun::world
