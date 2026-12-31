// Slopes that nobody is to climb: they roll whoever touches them down, towards the nearest path.
#include <algorithm>
#include <vector>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/way.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = 0;         // +34
    float strength = 0;         // +50: the speed down is five times that
    bool onlyCars = false;      // +55
    bool passThrough = false;   // +5d
    MessageList messages;       // +60
    // Loaded, but nothing reads them (0xef650 is the only method)
    float distance = 0, factor = 0, offset = 0, speedScale = 0;  // +38, +3c, +40, +58
    V3 damping;                                                  // +44
    bool once = false, stops = false;                            // +54, +5c
    void load(Fields& f) override {
        f("m1_sensorId", sensor);
        f("m1_rollDistance", distance);
        f("m1_rollFactor", factor);
        f("m1_rollFactorOffset", offset);
        f("m1_rollDamping", damping);
        f("m1_gravityScale", strength);
        f("m1_once", once);
        f("m1_onlyCars", onlyCars);
        f("m1_speedScale", speedScale);
        f("m1_disableDriving", stops);
        f("m1_skipPrim", passThrough);
        f("m1_rollMsgs", messages);
    }
};

struct UnclimbableTerrain final : Func {
    using Func::Func;
    MessageList messages;            // +14
    uint32_t step_ = 0;              // +1c
    std::vector<const Pack*> known;  // +20: rolled in this step; only compared
    void load(Fields& f) override { f("m0_rollMsgs", messages); }

    physics::Answer contact(const physics::Contact& c) override {  // 0xef650
        auto& s = static_cast<Shared&>(*shared);
        if (!funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        const physics::Answer answer = s.passThrough ? physics::Answer::Ignore : physics::Answer::Go;
        if (step_ != world.stepCount()) step_ = world.stepCount(), known.clear();
        Pack& other = *c.other->pack->owner;
        if (s.onlyCars && other.kind() != 6) return answer;
        Frame& root = other.root();
        if (physics::pointBack(worldPlace(), root.place().position).z < 0.0) return answer;
        if (std::find(known.begin(), known.end(), &other) != known.end()) return answer;
        V3 at, along;
        if (world.setup.rules.overdrive()) at = landingOnPath(world, c.otherPoint);  // PS2 0x2d1450
        else wayOf(other).at(at, along);
        const double y = at.y - root.place().position.y;  // as it is in the register, before it is stored
        V3 way(at.x - root.place().position.x, y, 0);
        if (y * c.normal.y + way.x * c.normal.x > 0.0) return answer;
        known.push_back(&other);
        physics::normalize(way);
        const double speed = static_cast<double>(s.strength) * 5.0;
        const V3 roll = physics::cross({0, 0, 1}, way);
        world.space->drag(*root.body, {way * speed, roll * 4.0}, 24);
        if (funcs::Car* car = funcs::carOf(other)) car->takeOver(0.125, 2, physics::CarControl::kDisableStickiness);
        const Delivery delivery = deliveryOf(c);
        world.send(s.messages, this, &root, &delivery);
        world.send(messages, this, &root, &delivery);
        return answer;
    }
};

}  // namespace

RERUN_FUNC(jh_UnclimbableTerrain, Shared, UnclimbableTerrain);

}  // namespace rerun::world
