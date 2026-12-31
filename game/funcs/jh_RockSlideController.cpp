// The rock slide of DS2 (0xda0f0): lets its rocks go, pushes them for a while, and makes new ones when all are gone.
#include <algorithm>
#include <string>
#include <vector>

#include "funcs/arena.h"
#include "funcs/chance.h"
#include "funcs/rock_slide.h"
#include "funcs/weapon.h"
#include "funcs/whose.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t group = 0, number = 0;            // +34, +38
    float again = 0, ready = 0;               // +3c, +40: so long after they were let go the first look for new ones, and after that until the next slide
    float speed = 0, spread = 0, pushes = 0;  // +44, +48, +4c
    V3 way;                                   // +50
    float lives = 0;                          // +5c
    int32_t score = 0;                        // +60
    MessageList releases;                     // +64
    void load(Fields& f) override {
        f("m1_rockTargetGroupId", group), f("m1_rockTargetNumber", number), f("m1_resetTime", again), f("m1_readyTime", ready);
        f("m1_pushSpeed", speed), f("m1_pushSpeedOffset", spread), f("m1_pushTime", pushes), f("m1_pushDir", way);
        f("m1_rockLifetime", lives), f("m1_killScoreId", score), f("m1_releaseMsgs", releases);
    }
};

struct Controller final : Func, funcs::RockSlide {
    using Func::Func;
    struct Rock {
        Weak<Pack> pack;
        std::string name;
        physics::Pose place;
    };
    bool on = false, ready_ = false;  // +14, +15
    float since = 0;                  // +18: it begins with 0, so that the rocks are pushed for the first seconds of a level, too
    std::vector<Rock> rocks;          // +1c
    Weak<Pack> killer_;               // +20

    void drop() override { rocks.clear(), killer_ = {}, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(ready_), h.add(since), h.add(killer_);
        for (const Rock& r : rocks) h.add(r.pack), h.add(r.place);
    }

    void packActive(bool active) override {
        if (active) world.after(0, {[](World&, Object* self, int) { static_cast<Controller*>(self)->begin(); }, this, 0});
        else on = false, rocks.clear();
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Command) {
            if (!on || !ready_) return;
            if (static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) {
                killer_ = funcs::whoseIs(*delivery.from->pack);
                release();
            }
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xda200
        const Shared& s = data();
        if (!on || !(static_cast<double>(world.time()) - since <= s.pushes)) return;
        for (Rock& rock : rocks) {
            if (!rock.pack || !rock.pack->active) {
                rock.pack = {};
                continue;
            }
            physics::Frame& root = *rock.pack->root().body;
            const double mass = physics::wholeBody(root).bundledMass;
            const physics::f32 fast = funcs::aside(world.random) * s.spread + s.speed;
            const V3 way = physics::rotate(worldPlace().turn, s.way);
            const physics::f32 y = way.y * static_cast<double>(fast), z = way.z * static_cast<double>(fast);
            world.space->push(root, {{way.x * static_cast<double>(fast) * mass, y * mass, z * mass}, {}});
        }
    }

    void release() override {
        const Shared& s = data();
        since = world.time();
        ready_ = false;
        for (Rock& rock : rocks) {
            if (rock.pack && rock.pack->active) world.after(s.lives, {end, this, static_cast<int>(rock.pack->id)});
            else rock.pack = {};
        }
        world.after(s.again, {[](World&, Object* self, int) { static_cast<Controller*>(self)->makeNew(); }, this, 0});
        send(static_cast<Shared&>(*shared).releases, &pack()->rootPack()->root());
    }
    bool ready() const override { return ready_; }
    Pack* killer() const override { return killer_.get(); }
    int points() const override { return funcs::points(data().score); }
    bool holds(int32_t group, int32_t number) const override { return data().group == group && data().number == number; }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void begin() {  // 0xdacd0
        if (packInactive) return;
        on = true;
        since = 0;
        for (Pack* rock : funcs::findTargets(world, data().group, data().number)) rocks.push_back({rock, rock->shared->name(), rock->root().place()});
        ready_ = true;
    }

    // 0xd9f90: when nobody looks
    static void end(World& w, Object* object, int id) {
        auto& self = *static_cast<Controller*>(object);
        if (self.packInactive) return;
        const auto found = std::find_if(w.active.begin(), w.active.end(), [&](const Ref<Pack>& p) { return static_cast<int>(p->id) == id; });
        if (found == w.active.end() || !(*found)->active) return;
        const Ref<Pack> rock = *found;
        if (w.onAScreen(*rock)) w.after(1, {end, object, id});
        else rock->setDamage(5);
    }

    void makeNew() {  // 0xda390
        if (packInactive) return;
        if (std::any_of(rocks.begin(), rocks.end(), [](const Rock& r) { return r.pack && r.pack->active; })) {
            world.after(1, {[](World&, Object* self, int) { static_cast<Controller*>(self)->makeNew(); }, this, 0});
            return;
        }
        for (Rock& rock : rocks) {
            const Ref<Pack> made = funcs::throwBatch(world, rock.name, rock.place, {});
            if (made) made->sendSpawned(frame.get(), this);
            rock.pack = made.get();
            if (!made) continue;
            if (physics::SoftBody* soft = world.space->softBodies().bend(*made->root().body)) {  // it grows
                const double least = world.setup.rules.overdrive() ? 1 / 256.0 : 0;  // PS2 0x2f8e10
                soft->scale({least, least, least});
                if (soft->priority < 3) {
                    soft->priority = 2;
                    if (world.setup.rules.overdrive()) soft->setSpring(7, 0);
                    else soft->setForce({15, 10});
                }
            }
        }
        world.after(data().ready, {[](World&, Object* self, int) {  // 0xd9f00
                                       if (auto& own = *static_cast<Controller*>(self); !own.packInactive) own.ready_ = true;
                                   },
                                   this, 0});
    }
};

}  // namespace

RERUN_FUNC(jh_RockSlideController, Shared, Controller);

}  // namespace rerun::world
