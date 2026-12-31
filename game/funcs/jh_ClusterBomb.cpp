// A small bomb out of the canister: explodes when a car touches it, or a while after it was switched on
#include <cmath>

#include "funcs/chance.h"
#include "funcs/explosion.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct BombShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float fuse = 0, fuseSpread = 0;  // +34, +38
    float hard = 0;                  // +3c
    world::MessageList hits;         // +40: when it hits something else faster than that
    void load(world::Fields& f) override {
        f("m1_fuseTime", fuse), f("m1_fuseTimeOffset", fuseSpread), f("m1_hitSpeedThreshold", hard), f("m1_hitMsgs", hits);
    }
};

class Bomb final : public world::Func {
public:
    using Func::Func;

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xeddf0
        if (message.kind == world::MessageKind::Spawned) {
            exploder_ = dynamic_cast<Exploder*>(pack()->find("jh_Exploder", false));
        } else if (message.kind == world::MessageKind::SetSwitch && static_cast<const world::SetSwitch&>(message).value == 1) {
            const physics::f32 fuse = aside(world.random) * data().fuseSpread + data().fuse;
            if (exploder_) world.after(fuse.value(), {&explode, exploder_.get(), 0});
            if (world.setup.rules.overdrive()) {
                if (burnsUntil_ == 0) world.early.emplace_back(this);
                burnsUntil_ = world.ticks() + static_cast<uint32_t>(fuse.value() * 120);
            }
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (deliveryOf(c).from->pack->rootPack()->kind() == 6) {
            if (!exploder_) return physics::Answer::Go;
            world.forget(exploder_.get(), &explode);
            exploder_->explode();
        } else if (data().hard < std::abs(c.speed.value())) {
            world.send(static_cast<BombShared&>(*shared).hits, this, frame.get(), nullptr);
        }
        return physics::Answer::Go;
    }

    // HD 0x1861f8: a spark out of its top in every step until the fuse has burnt down
    bool early() override {
        if (!frame || world.ticks() > burnsUntil_) {
            burnsUntil_ = 0;
            return false;
        }
        world.bursts.topSpark(world, frame->place(), frame->speed().linear);
        return true;
    }

    void state(world::StateHash& h) const override { Func::state(h), h.add(exploder_); }

private:
    const BombShared& data() const { return static_cast<const BombShared&>(*shared); }
    static void explode(world::World&, Object* exploder, int) { static_cast<Exploder*>(exploder)->explode(); }  // 0xebb40

    world::Weak<Exploder> exploder_;  // +14
    uint32_t burnsUntil_ = 0;         // HD +14, for the eye only
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_ClusterBomb, rerun::funcs::BombShared, rerun::funcs::Bomb);
}
