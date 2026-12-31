// A pack that somebody has moved goes away after a while, to come back at its place.
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    float seconds = 0;  // +34
    void load(Fields& f) override { f("m1_timeDelay", seconds); }
};

struct AutoRespawn final : Func {
    using Func::Func;
    physics::V3 stood;  // +14
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(stood);
    }
    void packActive(bool active) override {  // 0xb4b70
        if (!active) return;
        stood = frame->body->pose.position;
        lookLater();
    }

private:
    void lookLater() {
        const float seconds = static_cast<const Shared&>(*shared).seconds;
        world.after(seconds + seconds, {[](World&, Object* self, int) { static_cast<AutoRespawn*>(self)->look(); }, this, 0});
    }
    void look() {  // 0xb4ae0
        if (packInactive) return;
        const physics::V3 away = frame->body->pose.position - stood;
        if (away.x * away.x + away.y * away.y + away.z * away.z == 0.0) lookLater();
        else pack()->fade();
    }
};

}  // namespace

RERUN_FUNC(cf_AutoRespawnWhenHit, Shared, AutoRespawn);

}  // namespace rerun::world
