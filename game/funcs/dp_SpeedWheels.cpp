// Two wheels that turn against each other (0x8d8a0): a car between them is squeezed and shot out in front; from the side they throw it off.
#include <algorithm>
#include <cmath>

#include "funcs/car.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float turns = 5;                  // +34
    float launch = 64, rebound = 64;  // +38, +3c
    Ref<Object> ejects;               // +44
    void load(Fields& f) override {
        float warp = 0;               // +40: nothing reads it
        f("m1_rotSpeed", turns), f("m1_launchAccel", launch), f("m1_reboundAccel", rebound), f("m1_warpForceScale", warp), f("m1_SoundEject", ejects);
    }
};

struct SpeedWheels final : Func {
    using Func::Func;
    float quiet = 0;  // +14: until then

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(quiet);
    }

    void receive(const Message& message, const Delivery& delivery) override {
        if (message.kind == MessageKind::Spawned) {
            pack()->rootPack()->setSignal(1, static_cast<float>(data().turns * 4.0));
            pack()->rootPack()->setSignal(2, static_cast<float>(data().turns * -4.0));
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const uint8_t part = c.form ? c.form->type : c.shape->byte(0x0e);  // 4, 5: the wheels; 6: between them
        if (c.otherShape->byte(0x0f) & 0x10) return part == 6 ? physics::Answer::Stop : physics::Answer::Go;
        Pack& other = *c.other->pack->owner->rootPack();
        const physics::Pose own = worldPlace();
        const double turns = data().turns;
        float strong = data().rebound;
        V3 push;
        if (part == 4 || part == 5) {
            const V3 wheel = turning(part - 3).pose.position;
            V3 off{c.middle.x - wheel.x, c.middle.y - wheel.y, 0};
            physics::normalize(off);
            const V3 up = physics::axisZ(own.turn);
            push = physics::cross((part == 4 ? up : -up) * turns, off);
        } else if (part == 6) {
            squeeze(other);
            if (physics::pointBack(own, c.middle).x > -1) {
                strong = data().launch;
                push = physics::axisX(own.turn) * turns;
                if (quiet < world.time()) {
                    quiet = static_cast<float>(static_cast<double>(world.time()) + 0.25);
                    if (const auto* one = dynamic_cast<const Resource*>(data().ejects.get())) world.hear(*this, {&one->data, worldPoint(), {}});
                }
            }
        }
        physics::Frame& root = *other.root().body;
        const f32 force = static_cast<double>(strong) * physics::wholeBody(root).bundledMass;
        world.space->push(root, {push * static_cast<double>(force), {}});
        using Control = physics::CarControl;
        if (funcs::Car* car = funcs::carOf(other)) car->takeOver(0.1f, 2, Control::kDisableStickiness | Control::kDisableFlightStabilizer);
        return part == 6 ? physics::Answer::Stop : physics::Answer::Go;
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    physics::Frame& turning(int signal) const {  // 0x8d820, 0x8d860
        const auto& below = pack()->rootPack()->root().body->children;
        return **std::find_if(below.begin(), below.end(), [&](const physics::Frame* f) { return f->body->signal == signal; });
    }

    // 0x8d430: what of it is less than 3 before or behind the wheels goes towards the middle between them; a second later its form is as it was
    void squeeze(Pack& other) {
        physics::Frame& root = *other.root().body;
        physics::SoftBodies& all = world.space->softBodies();
        constexpr physics::SoftForm kForm{0, physics::SoftForm::Beam};
        physics::SoftBody& soft = all.change(root, kForm);
        const physics::Pose own = worldPlace(), its = root.pose;
        if (soft.priority <= 6) soft.priority = 6, soft.setForce({1000, 1});
        physics::SoftPoints by = soft.rest(kForm);
        for (V3& p : by.at) {
            const V3 at = physics::pointBack(own, physics::point(its, p));
            p = {};
            const f32 along = std::fabs(at.x);
            if (!(along < 3) || std::fabs(at.y) <= 0.25) continue;
            const V3 way = physics::axisY(own.turn) * -static_cast<double>(at.y);
            p = physics::rotateBack(its.turn, way * ((3.0 - static_cast<double>(along)) * static_cast<double>(0.333333343f)));
        }
        soft.push(by, f32(soft.spring.way / (all.time.rate - soft.spring.speed)));
        const auto number = static_cast<int>(other.id);
        world.forget(this, release, number);
        world.after(1, {release, this, number});
    }
    static void release(World& world, Object*, int number) {  // 0x8d3a0
        for (const Ref<Pack>& pack : world.active)
            if (static_cast<int>(pack->id) == number) return world.space->restore(*pack->root().body);
    }
};

}  // namespace

RERUN_FUNC(dp_SpeedWheels, Shared, SpeedWheels);

}  // namespace rerun::world
