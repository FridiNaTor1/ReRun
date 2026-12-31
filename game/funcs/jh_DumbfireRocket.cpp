// The rocket of the booster, once it is let go: up a little first, then straight ahead until it hits something
#include "funcs/arena.h"
#include "physics/constraints.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float armTime = 0;                      // +34
    int32_t sensor = 0, thrustSignal = 0;   // +38, +3c
    float thrust = 0;                       // +40: as an acceleration
    bool popsUp = false;                    // +44
    float height = 0, upTime = 0;           // +48, +4c
    MessageList up, ahead, hits;            // +50, +58, +60
    void load(Fields& f) override {
        f("m1_armTime", armTime), f("m1_collisionSensorId", sensor), f("m1_thrustSignalId", thrustSignal), f("m1_launchAccel", thrust), f("m1_doPopup", popsUp);
        f("m1_popupHeight", height), f("m1_popupTime", upTime), f("m1_popupMsgs", up), f("m1_launchMsgs", ahead), f("m1_collisionMsgs", hits);
        if (world.setup.rules.overdrive() && thrust == 1250) {
            thrust = 900;
            // Xbox launches timer, damper and sound. HD switches the damper on at lift and plays only the sound at launch.
            if (up.empty() && ahead.size() == 3 && ahead[0]->kind == MessageKind::SetSwitch &&
                ahead[1]->kind == MessageKind::SetSwitch && ahead[2]->kind == MessageKind::PlaySound) {
                up = {ahead[1]};
                ahead.erase(ahead.begin(), ahead.begin() + 2);
            }
        }
    }
};

class Rocket final : public Func {
public:
    using Func::Func;

    void packActive(bool active) override {  // 0xedb70
        if (active) {  // 0xed780
            const Shared& s = data();
            const f32 mass = physics::wholeBody(*pack()->root().body).bundledMass;
            ready_ = true;
            phase_ = Phase::Waits;
            up_ = static_cast<double>(s.height) * mass / (static_cast<double>(s.upTime) * s.upTime * 0.5);
            ahead_ = static_cast<double>(s.thrust) * mass;
        } else {  // 0xedb50
            ready_ = false;
            world.forget(this, &popUp), world.forget(this, &launch);
        }
    }

    void receive(const Message& message, const Delivery& delivery) override {  // 0xed8b0
        if (message.kind == MessageKind::Command) {
            if (!ready_) return;
            if (static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0 && phase_ == Phase::Waits) {
                const Shared& s = data();
                world.after(world.stepLength(), {s.popsUp ? &popUp : &launch, this, 0});
                if (Pack* on = pack()->rootPack(); on != pack()) {
                    const f32 apart = s.popsUp ? static_cast<double>(s.armTime) + s.upTime : static_cast<double>(s.armTime);
                    world.space->ignore(*pack()->body, *on->body, apart);
                    if (world.setup.rules.overdrive()) pack()->detach(false);  // PS2 0x2d3c70, 0x1ce010
                    else pack()->detachLater(false);
                }
            }
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const Shared& s = data();
        if (!ready_ || phase_ != Phase::Flies || !funcs::sensorHears(s.sensor, c)) return physics::Answer::Go;
        const Delivery from = deliveryOf(c);
        if (const auto kind = from.from->pack->kind(); kind == 4 || kind == 9) return physics::Answer::Go;
        if (s.armTime <= static_cast<double>(world.time()) - since_ && !s.hits.empty()) world.send(lists().hits, this, frame.get(), nullptr);
        return physics::Answer::Go;
    }

    void step() override {  // 0xeda20
        if (!ready_ || phase_ == Phase::Waits || pack()->rootPack() != pack()) return;
        const Shared& s = data();
        if (phase_ == Phase::Rises && s.upTime < static_cast<double>(world.time()) - since_) {
            launch(world, this, 0);
        } else {
            const physics::Q4 turn = frame->place().turn;
            V3 force = phase_ == Phase::Rises ? axisZ(turn) * static_cast<double>(up_) : axisX(turn) * static_cast<double>(ahead_);
            if (world.setup.rules.overdrive() && phase_ == Phase::Flies) {
                // PS2 0x2d37a0 damps the two components across the thrust axis.
                const V3 v = rotateBack(turn, frame->speed().linear);
                force += rotate(turn, {0, -v.y, -v.z}) * static_cast<double>(physics::wholeBody(*frame->body).bundledMass);
            }
            world.space->push(*frame->body, {force, {}});
        }
        if (s.thrustSignal >= 0 && s.thrustSignal <= 3) pack()->setSignal(s.thrustSignal + 1, 1);
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(static_cast<uint8_t>(phase_)), h.add(since_), h.add(up_), h.add(ahead_);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Shared& lists() const { return static_cast<Shared&>(*shared); }

    static void popUp(World& world, Object* object, int) {  // 0xed830
        auto* self = static_cast<Rocket*>(object);
        if (self->packInactive) return;
        self->since_ = world.time();
        self->phase_ = Phase::Rises;
        if (auto& list = self->lists().up; !list.empty()) world.send(list, self, self->frame.get(), nullptr);
    }
    static void launch(World& world, Object* object, int) {  // 0xed870
        auto* self = static_cast<Rocket*>(object);
        if (self->packInactive) return;
        self->since_ = world.time();
        self->phase_ = Phase::Flies;
        if (auto& list = self->lists().ahead; !list.empty()) world.send(list, self, self->frame.get(), nullptr);
    }

    enum class Phase : uint8_t { Waits = 1, Rises, Flies };
    bool ready_ = false;           // +14
    Phase phase_ = Phase::Waits;   // +18
    float since_ = 0;              // +1c
    f32 up_, ahead_;               // +20, +24: forces
};

}  // namespace
RERUN_FUNC(jh_DumbfireRocket, Shared, Rocket);
}  // namespace rerun::world
