// The castle's drawbridge: a command lets it bulge, fall down and lie there swollen, the next one raises it. In the later versions (PS2 0x30dd00,
// 0x30d560) every command keeps it down for two more seconds, then it goes up by itself; its sensor sends one each second that a car is near.
#include <algorithm>
#include <cmath>

#include "funcs/pull.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t signal = 0;                       // +34
    float downSpeed = 0, upSpeed = 0;         // +38, +3c: in a second
    float growLength = 0, growWidth = 0;      // +40, +44
    float bulgeTime = 0, bulge = 0;           // +48, +4c
    float lowered = 0;                        // +50: the angle
    Ref<Object> loweredSound, raisedSound;    // +5c, +6c
    MessageList drops, rises, down, up;       // +74, +7c, +84, +8c
    void load(Fields& f) override {
        Ref<Object> lowering, raising;        // +54, +64: nothing plays these two
        f("m1_rotateSignalId", signal), f("m1_downSpeed", downSpeed), f("m1_upSpeed", upSpeed);
        f("m1_growLength", growLength), f("m1_growWidth", growWidth), f("m1_buldgeTime", bulgeTime), f("m1_buldgeFactor", bulge);
        f("m1_loweredAngle", lowered);
        f("m1_loweringSound", lowering), f("m1_loweredSound", loweredSound), f("m1_raisingSound", raising), f("m1_raisedSound", raisedSound);
        f("m1_startDropMsgs", drops), f("m1_startRaiseMsgs", rises), f("m1_stopDropMsgs", down), f("m1_stopRaiseMsgs", up);
    }
};

class Drawbridge final : public Func {
public:
    using Func::Func;

    void runs(bool on) override {
        if (!on) ready_ = false;
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0xc67d0
        if (message.kind == MessageKind::Spawned) {
            if (world.setup.rules.overdrive()) ready_ = true, state_ = State::Up, angle_ = until_ = 0;
            else world.after(0, {[](World&, Object* self, int) { static_cast<Drawbridge*>(self)->begin(); }, this, 0});
        } else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0 && world.setup.rules.overdrive()) {
            until_ = std::max(until_, world.time());
        } else if (message.kind == MessageKind::Command && static_cast<uint8_t>(static_cast<const Command&>(message).command) == 0) {
            if (state_ == State::Up) startBulge();
            else if (state_ == State::Down) rise();
        }
        Func::receive(message, delivery);
    }

    void step() override {  // 0xc6860
        if (!ready_) return;
        if (world.setup.rules.overdrive()) return stepLater();
        const float left = static_cast<float>(std::abs(static_cast<double>(to_) - angle_));
        const bool there = std::abs(speed_) > left;
        switch (state_) {
            case State::None:
            case State::Up: break;
            case State::Bulges:
                if (world.time() < until_) bulge();
                else fall();
                break;
            case State::Drops:
                if (there) stop(State::Down, data().loweredSound, data().down);
                [[fallthrough]];
            case State::Down: grow(); break;
            case State::Rises:
                if (there) stop(State::Up, data().raisedSound, data().up);
                break;
        }
        if (std::abs(speed_) > 0.001f) angle_ = static_cast<float>(static_cast<double>(speed_) + angle_);
        pack()->setSignal(data().signal >= 0 && data().signal <= 3 ? data().signal + 1 : 0, angle_);
    }

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(ready_), h.add(static_cast<uint32_t>(state_)), h.add(angle_), h.add(to_), h.add(speed_), h.add(until_);
    }

private:
    enum class State : uint32_t { None = 0, Bulges = 1, Up, Drops, Down, Rises };

    Shared& data() { return static_cast<Shared&>(*shared); }
    Frame& root() const { return pack()->rootPack()->root(); }
    void say(MessageList& list) { world.send(list, this, &root()); }

    // The later model puts the deck directly on the hinge.
    physics::SoftBody* planks() const {
        physics::Frame* at = root().body;
        if (!at || at->children.empty()) return nullptr;
        at = at->children.front();
        if (!at->children.empty()) at = at->children.front();
        // PS2 0x19eb30, its way 1: whether the deck asks for it or not
        if (world.setup.rules.overdrive()) return &world.space->softBodies().force(*at);
        return world.space->softBodies().bend(*at);
    }
    void swing(double seconds) {  // 0xc64c0
        if (physics::SoftBody* soft = planks()) funcs::swing(*soft, static_cast<float>(seconds), 1, 9);
    }
    void push(const std::array<physics::V3, 7>& by) {
        auto* soft = planks();
        if (!soft) return;
        physics::SoftPoints change{{2, physics::SoftForm::Curved}, {by.begin(), by.end()}};
        if (soft->form().axis == 0) {
            // In the later frame z becomes x and x becomes z. The
            // three points at the far end now have widths -1,-1,+1.
            change.form.axis = 0;
            change.at[3] = {by[3].z, -by[3].y, 0};
            change.at[4] = change.at[5] = {by[4].z, 0, by[4].x};
            change.at[6] = {by[6].z, 0, by[5].x};
        }
        soft->push(change, f32(soft->spring.way / (world.space->softBodies().time.rate - soft->spring.speed)));
    }

    // The later versions' (PS2 0x30d560). `until_` is the time of the last command, and the end of the bulge
    void stepLater() {
        const bool wanted = world.time() <= static_cast<float>(until_ + 2.0);
        const auto turn = [&](float to) {
            angle_ = to;
            pack()->setSignal(data().signal >= 0 && data().signal <= 3 ? data().signal + 1 : 0, angle_);
        };
        switch (state_) {
            case State::None: break;
            case State::Up:
                if (!wanted) break;
                state_ = State::Bulges;  // 0x30da00
                stiffen(6);
                until_ = static_cast<float>(world.time() + data().bulgeTime);
                break;
            case State::Bulges:
                if (until_ <= world.time()) {  // 0x30d920
                    state_ = State::Drops, to_ = data().lowered;
                    stiffen(6);
                    say(data().drops);
                } else {
                    std::vector<physics::V3> by(7);
                    by[3].y = data().bulge * 8.0f;
                    pushLater(std::move(by));  // 0x30dc10
                }
                break;
            case State::Drops:
                turn(std::min(static_cast<float>(angle_ + data().downSpeed * world.stepLength()), data().lowered));
                if (angle_ == data().lowered) stop(State::Down, data().loweredSound, data().down);
                growLater();
                break;
            case State::Down:
                growLater();
                if (!wanted) {  // 0x30d990
                    state_ = State::Rises, to_ = 0;
                    stiffen(1);
                    say(data().rises);
                }
                break;
            case State::Rises:  // told again, it hurries up and comes down once it is there
                turn(std::max(static_cast<float>(angle_ - (wanted ? data().downSpeed : data().upSpeed) * world.stepLength()), 0.0f));
                if (angle_ == 0) stop(State::Up, data().raisedSound, data().up);
                break;
        }
    }
    void stiffen(double frequency) {  // 0x30da60
        if (physics::SoftBody* soft = planks(); soft && soft->priority < 10) soft->priority = 9, soft->setSpring(frequency, 1);
    }
    void pushLater(std::vector<physics::V3> by) {
        physics::SoftBody* soft = planks();
        if (!soft) return;
        const uint8_t axis = soft->form().axis;
        if (axis == 2)  // the Xbox's deck lies along z and with its other side up
            for (physics::V3& v : by) v = {0, -v.y, v.x};
        soft->push({{axis, physics::SoftForm::Curved}, std::move(by)}, f32(soft->spring.way / (world.space->softBodies().time.rate - soft->spring.speed)));
    }
    void growLater() {  // 0x30daf0: only longer
        const float length = data().growLength * 8.0f;
        std::vector<physics::V3> by(7);
        by[3].x = length * 0.5f, by[4].x = by[5].x = by[6].x = length;
        pushLater(std::move(by));
    }

    void begin() {  // 0xc63f0
        if (packInactive) return;
        ready_ = true;
        state_ = State::Up;
        angle_ = to_ = speed_ = until_ = 0;
    }
    void startBulge() {  // 0xc6790
        state_ = State::Bulges;
        swing(data().bulgeTime * 0.25);
        until_ = static_cast<float>(static_cast<double>(world.time()) + data().bulgeTime);
    }
    void bulge() {  // 0xc65f0
        std::array<physics::V3, 7> by{};
        by[3].y = data().bulge * -8.0;
        push(by);
    }
    void grow() {  // 0xc6510
        const double length = data().growLength * 8.0, width = data().growWidth * 5.0;
        std::array<physics::V3, 7> by{};
        by[3].z = length * 0.5;
        by[4].z = by[5].z = by[6].z = length;
        by[4].x = -width, by[5].x = width;
        push(by);
    }
    void turnTo(State state, float to, float speed, double part) {
        state_ = state;
        to_ = to;
        const double way = static_cast<double>(to) - angle_;
        speed_ = static_cast<float>(static_cast<double>(world.stepLength()) * speed);
        if (way < 0) speed_ = -speed_;
        swing(std::abs(way / speed) * part);
    }
    void fall() {  // 0xc6690
        turnTo(State::Drops, data().lowered, data().downSpeed, 1);
        say(data().drops);
    }
    void rise() {  // 0xc6710
        turnTo(State::Rises, 0, data().upSpeed, 0.75);
        say(data().rises);
    }
    void stop(State state, const Ref<Object>& sound, MessageList& list) {
        state_ = state;
        speed_ = 0;
        angle_ = to_;
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, worldPoint(), {}});
        say(list);
    }

    bool ready_ = false;                   // +14
    float angle_ = 0, to_ = 0, speed_ = 0; // +18, +1c, +20: speed in a step
    float until_ = 0;                      // +24
    State state_ = State::None;            // +28
};

}  // namespace

RERUN_FUNC(jh_smashing_drawbridge, Shared, Drawbridge);

}  // namespace rerun::world
