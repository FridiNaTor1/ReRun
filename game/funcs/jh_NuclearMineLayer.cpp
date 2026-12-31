// The single mine on the rear mount. PS2 0x2ed270, 0x2ed550 and 0x2edab0.
#include "funcs/explosion.h"
#include "funcs/mine_layer.h"
#include "funcs/pull.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/births.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct LayerShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    std::string mine;
    physics::V3 place, turn;
    int32_t mineFunc = 0, signal = 0;
    float launch = 0;
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_minePid", mine), f("m1_mineFuncId", mineFunc), f("m1_loadLc", place);
        f("m1_loadZYX", turn), f("m1_launchV", launch), f("m1_rotateSignalId", signal);
    }
};

class MineLayer final : public Weapon {
public:
    using Weapon::Weapon;
    Ammo ammo() const override { return {Ammo::Count, fired_ ? 0.0f : 1.0f, 1}; }

    void packActive(bool on) override {
        if (on) {
            fired_ = false;
            world.after(0, {&loadMine, this, 0});
        } else {
            mine_ = nullptr;
            world.forget(this, &loadMine);
        }
        Weapon::packActive(on);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {
        if (message.kind == world::MessageKind::SetSwitch && static_cast<const world::SetSwitch&>(message).value == 1 &&
            !fired_ && mine_ && mine_->active && mine_->shallBeActive)
            release();
        Func::receive(message, delivery);
    }

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(mine_), h.add(fired_);
    }

private:
    world::Weak<world::Pack> mine_;
    bool fired_ = false;

    static void loadMine(world::World&, Object* object, int) {
        auto& self = *static_cast<MineLayer*>(object);
        if (self.packInactive || !self.pack()->holder()) return;
        const auto& s = static_cast<const LayerShared&>(*self.shared);
        self.mine_ = loadMineRound(self, s.mine, s.place);
    }

    void release() {
        fired_ = true;
        releaseMine(*this, *mine_, static_cast<const LayerShared&>(*shared).mine);
    }
};

}  // namespace

world::Pack* loadMineRound(Weapon& layer, std::string_view batch, const physics::V3& place) {
    auto& world = layer.world;
    auto& frame = *layer.frame;
    physics::Pose at{place, {}};
    turnAbout(at.turn, 2, 3.1415927f);
    const auto made = throwBatch(world, batch, multiply(frame.place(), at), frame.speed());
    if (!made) return nullptr;
    if (auto* exp = dynamic_cast<Exploder*>(made->find("jh_Exploder", false))) {
        exp->by = layer.holder();
        exp->weapon = &layer;
    }
    made->standAside(true);
    made->attachLater(frame, at);
    if (auto* body = world.space->softBodies().bend(*made->root().body)) {
        body->scale({1.0 / 256, 1.0 / 256, 1.0 / 256});
        body->setSpring(7, 0);  // PS2 0x16c710 takes frequency and damping
    }
    return made.get();
}

void releaseMine(Weapon& layer, world::Pack& mine, std::string_view batch) {
    auto& world = layer.world;
    world::Births::record(layer.pack(), mine, batch);
    mine.detach(false);
    mine.standAside(false);
    world.space->ignore(*mine.body, *layer.holder()->body, 0.25);
    const world::Ref<world::Command> command = new world::Command(world);
    if (auto* fuse = mine.find("jh_NuclearMine", false)) fuse->receive(*command, {});

    // PS2 0x2ed550. The freed joint and this step's frame start at the same speed.
    auto speed = layer.frame->speed();
    speed.linear += rotate(layer.frame->place().turn, {-4, 0, 4});
    mine.setSpeed(speed);
    mine.body->root().speed = speed;

    growRound(world, world.space->softBodies().force(*mine.root().body), 64, true);
    layer.pack()->detach(true);
}
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_NuclearMineLayer, rerun::funcs::LayerShared, rerun::funcs::MineLayer);
}
