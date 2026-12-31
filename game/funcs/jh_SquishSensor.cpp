// What is pressed between two sensors, one on each side of it, is pushed out or wrecked: doors, bridges and ramps that close.
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensors[2] = {};       // +34, +38
    bool passThrough[2] = {};      // +3c, +3d
    float returnDelay = 0;         // +40
    float force = 0;               // +44
    bool byMass = false;           // +48: the force is an acceleration
    bool wrecks = false;           // +49: none on the disc
    void load(Fields& f) override {
        f("m1_sensor0Id", sensors[0]);
        f("m1_sensor1Id", sensors[1]);
        f("m1_cancelSensor0", passThrough[0]);
        f("m1_cancelSensor1", passThrough[1]);
        f("m1_respawnDelay", returnDelay);
        f("m1_pushForce", force);
        f("m1_scaleForceByMass", byMass);
        f("m1_kill", wrecks);
    }
};

struct SquishSensor final : Func {
    using Func::Func;
    struct Touch {
        Weak<Pack> pack;
        V3 at;  // from its middle
    };
    bool on = false;                // +14
    std::vector<Touch> touches[2];  // +18, +1c: in this step

    void drop() override { touches[0].clear(), touches[1].clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on);
        for (const auto& side : touches)
            for (const Touch& t : side) h.add(t.at);
    }

    void packActive(bool active) override {  // 0xf5260
        if (active) on = acts();
        else touches[0].clear(), touches[1].clear();
    }
    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::SetSwitch) on = static_cast<const SetSwitch&>(message).value == 1;
        Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {  // 0xf5580
        const auto& s = static_cast<const Shared&>(*shared);
        const int side = funcs::isSensor(s.sensors[0], c) ? 0 : funcs::isSensor(s.sensors[1], c) ? 1 : 2;
        if (side == 2) return physics::Answer::Go;
        Pack& other = *c.other->pack->owner->rootPack();
        if (on && (other.kind() == 6 || other.shared->brittle))
            touches[side].push_back({&other, deliveryOf(c).place.position - other.root().place().position});
        return s.passThrough[side] ? physics::Answer::Ignore : physics::Answer::Go;
    }

    void step() override {  // 0xf4ef0
        const auto there = [](const Touch& t) { return t.pack && t.pack->active && t.pack->shallBeActive; };
        for (size_t i = touches[0].size(); i-- > 0;)
            for (size_t k = touches[1].size(); k-- > 0;) {
                if (!there(touches[0][i])) break;
                if (!there(touches[1][k])) continue;
                const Touch &a = touches[0][i], &b = touches[1][k];
                if (a.pack.get() == b.pack.get() && a.at.x * b.at.x + a.at.y * b.at.y + a.at.z * b.at.z < 0.0) press(*a.pack);
            }
        touches[0].clear(), touches[1].clear();
    }

private:
    void press(Pack& other) {
        const auto& s = static_cast<const Shared&>(*shared);
        if (s.wrecks) {
            Func* comment = pack()->find("dwKillCommentary", false);
            if (auto* custom = dynamic_cast<funcs::CustomCar*>(other.find("dp_CustomCar", false))) custom->crushed();
            other.returnDelay = s.returnDelay;
            other.setDamage(5, pack(), comment);
            return;
        }
        V3 way = other.root().place().position - worldPoint();
        const bool later = world.setup.rules.overdrive();
        if (later && !(way.z > 0)) way.z = 0;
        physics::normalize(way);
        if (later) way.z = way.z + 0.5;  // never down, and always half as much up on top (PS2 0x2ca130, HD 0x11e7e4 to 0x11e820)
        way = way * static_cast<double>(s.force);
        physics::Frame& root = *other.root().body;
        if (s.byMass) way = way * physics::wholeBody(root).bundledMass;
        world.space->push(root, {way, {}});
    }
};

}  // namespace

RERUN_FUNC(jh_SquishSensor, Shared, SquishSensor);

}  // namespace rerun::world
