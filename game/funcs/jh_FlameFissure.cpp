// A crack in the ground of the jungle: now and then a flame rises somewhere in it, then the next ones on both sides, one after the other
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/flame_fissure.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct FissureShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    float every = 0, spread = 0;  // +34, +38: seconds
    float apart = 0;              // +3c: from one flame to the next
    int32_t loud = 0;             // +40: every so many of them tells the arena

    void load(world::Fields& f) override {
        f("m1_startTime", every), f("m1_startTimeOffset", spread), f("m1_adjacentStartTime", apart), f("m1_flameMsgStep", loud);
    }
};

struct Fissure final : world::Func {
    using Func::Func;

    void packActive(bool active) override {  // 0xcbee0
        if (active) {
            world.after(0, {&begin, this, 0});
        } else {  // 0xcbe80
            on_ = false;
            flames_.clear();
            world.forget(this, &begin);
            world.forget(this, &burst);
        }
    }

    void drop() override {
        flames_.clear(), weapon_ = {};
        Func::drop();
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        h.add(on_), h.add(weapon_);
        for (const auto& flame : flames_) h.add(flame);
    }

private:
    const FissureShared& data() const { return static_cast<const FissureShared&>(*shared); }

    static void begin(world::World&, Object* object, int) {  // 0xcbc90
        auto* self = static_cast<Fissure*>(object);
        if (self->packInactive) return;
        self->on_ = true;
        self->weapon_ = self->pack()->find("dwKillCommentary", false);
        // Its flames: what else has the number of its own target
        if (const auto numbers = targetNumbers(*self->pack())) {
            for (world::Pack* one : findTargets(self->world, numbers->first, -1)) {
                if (one == self->pack()) continue;
                auto* flame = dynamic_cast<FissureFlame*>(one->find("jh_FlameFissureFlame", false));
                if (!flame) continue;  // the original would fall over it
                flame->weapon = self->weapon_;
                self->flames_.push_back(flame);
            }
        }
        self->next();
    }

    static void burst(world::World& world, Object* object, int) {  // 0xcb710
        auto* self = static_cast<Fissure*>(object);
        if (self->packInactive) return;
        const FissureShared& s = self->data();
        const int count = static_cast<int>(self->flames_.size());
        // PS2 0x306db0 clears the list shared by the flames before the first one rises.
        if (world.setup.rules.overdrive() && count && self->flames_.front()) self->flames_.front()->newBurst();
        int first = whole(world, static_cast<double>(world.random.next()) * count * static_cast<double>(3.051851e-05f));
        if (first >= count - 1) first = count - 1;
        if (first < 1) first = 0;
        for (int i = 0; i < count; i++) {
            const float when = physics::f32(std::abs(static_cast<double>(i - first)) * s.apart).value();
            world.after(when, {i % s.loud == 0 ? &FissureFlame::callLoud : &FissureFlame::callQuiet, self->flames_[static_cast<size_t>(i)].get(), 0});
        }
        self->next();
    }

    void next() { world.after(physics::f32(aside(world.random) * data().spread + data().every).value(), {&burst, this, 0}); }

    bool on_ = false;                                // +14
    std::vector<world::Weak<FissureFlame>> flames_;  // +18
    world::Weak<world::Func> weapon_;                // +1c
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_FlameFissure, rerun::funcs::FissureShared, rerun::funcs::Fissure);
}
