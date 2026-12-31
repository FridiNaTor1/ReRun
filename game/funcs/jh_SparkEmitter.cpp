// DS2's fuse (0xd6d90): a command lights it, its pack then goes along the paths, and the targets of its group that it comes to are gone until it can
// be lit again.
#include <cmath>

#include "funcs/arena.h"
#include "funcs/path_controller.h"
#include "funcs/whose.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float comesBack = 0, burns = 0, step = 0;  // +34, +38, +44
    MessageList start, stop;                   // +48, +50
    void load(Fields& f) override {
        float way = 0, speed = 0;              // +3c, +40: nothing reads them
        f("m1_resetTime", comesBack), f("m1_fuseBurnDistance", burns), f("m1_fuseReflateKs", way), f("m1_fuseReflateKd", speed), f("m1_pathStep", step);
        f("m1_startMessages", start), f("m1_stopMessages", stop);
    }
};

struct SparkEmitter final : Func, funcs::Owned {
    using Func::Func;
    MessageList start, stop;       // +14, +1c
    bool on = false;               // +24
    bool lit = false;              // +25
    bool ready = false;            // +26
    std::vector<Weak<Pack>> fuse;  // +30
    Weak<Func> way;                // +34

    Weak<Pack> lighter;  // PS2 0x2faa40: ownership follows the spark to the charge
    Pack* whose() const override { return lighter.get(); }

    void load(Fields& f) override { f("m0_startMessages", start), f("m0_stopMessages", stop); }
    void drop() override { start.clear(), stop.clear(), fuse.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(lit), h.add(ready);
        for (const Weak<Pack>& one : fuse) h.add(one);
        if (world.setup.rules.overdrive()) h.add(lighter);
    }
    void runs(bool now) override {
        if (!now) on = false;
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            world.after(0, {[](World&, Object* self, int) { static_cast<SparkEmitter*>(self)->begin(); }, this, 0});
        } else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0 && ready) {
            if (world.setup.rules.overdrive()) lighter = delivery.from ? funcs::whoseIs(*delivery.from->pack) : nullptr;
            lit = true, ready = false;  // 0xd6b50
            if (auto* paths = dynamic_cast<PathController*>(way.get())) paths->seek(0);
            say(static_cast<Shared&>(*shared).start), say(start);
        }
        Func::receive(message, delivery);
    }

    void step() override {
        auto* const paths = dynamic_cast<PathController*>(way.get());
        if (!on || !lit || !paths) return;
        pack()->rootPack()->setPlace(paths->next());
        auto& s = static_cast<Shared&>(*shared);
        if (paths->index == paths->count() - 1 && paths->part >= 1) {  // 0xfc970, 0xd6d10
            lit = false;
            // PS2 0x2fa8b0 resets the fuse two seconds after the blast.
            world.after(world.setup.rules.overdrive() ? 2.0f : s.comesBack, {[](World&, Object* self, int) {  // 0xd6c60
                auto& own = *static_cast<SparkEmitter*>(self);
                if (own.packInactive) return;
                own.ready = true;
                for (const Weak<Pack>& one : own.fuse)
                    if (one) one->hidden = false;
            }, this, 0});
            say(s.stop), say(stop);
        }
        for (const Weak<Pack>& one : fuse) {
            if (!one) continue;
            const V3 at = worldPoint(), there = one->root().place().position;
            const double x = static_cast<double>(at.x) - there.x, y = static_cast<double>(at.y) - there.y, z = static_cast<double>(at.z) - there.z;
            if (std::sqrt(x * x + y * y + z * z) < s.burns) one->hidden = true;
        }
    }

private:
    void say(MessageList& list) { world.send(list, this, &pack()->rootPack()->root()); }

    void begin() {  // 0xd6bb0
        if (packInactive) return;
        way = pack()->find("jh_PathController", false);
        if (auto* paths = dynamic_cast<PathController*>(way.get())) {
            paths->stepLength = static_cast<float>(static_cast<double>(world.stepLength()) * static_cast<const Shared&>(*shared).step * paths->count());
            paths->round = false;
        }
        if (const auto numbers = funcs::targetNumbers(*pack()))
            for (Pack* one : funcs::findTargets(world, numbers->first, numbers->second)) fuse.emplace_back(one);
        on = true, lit = false, ready = true;
    }
};

}  // namespace

RERUN_FUNC(jh_SparkEmitter, Shared, SparkEmitter);

}  // namespace rerun::world
