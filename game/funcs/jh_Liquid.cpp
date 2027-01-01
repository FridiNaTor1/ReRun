// Water and what else one can fall into: carries what touches it, brakes it, lets cars swim, splashes, and swallows what can sink.
#include <algorithm>
#include <cmath>
#include <utility>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/cinder.h"
#include "funcs/liquid.h"
#include "funcs/marks.h"
#include "funcs/sprite.h"
#include "funcs/weapon.h"
#include "funcs/wishes.h"
#include "physics/number.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/match_layout.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::V3;
using world::Pack;

struct LiquidShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    V3 linearDamping, angularDamping;  // +34, +40
    float buoyancy = 0;                // +4c
    float pushDistance = 0;            // +50: the surface is so far above the function
    bool allowSubmergedCamera = false; // +60
    float cameraFloatDistance = 0;     // +64
    float carThrust = 0, carTurn = 0;  // +68, +6c
    world::Ref<world::Object> enterSound, exitSound;  // +70, +78
    float immersedFrequency = 0;       // +80
    bool allowSinking = false;         // +84
    bool neverSinkFlags = false;       // +85
    float sinkDepth = 0;               // +88
    world::MessageList enter, exit, immersed;  // +8c, +94, +9c
    std::string attached;              // +a4: hangs on a car while it is in there
    std::string splash;                // +b0
    bool clampToSurface = false;       // +b8
    void load(world::Fields& f) override {
        V3 cameraPlace;       // +54
        float checkDelay = 0; // +ac: nothing reads these two
        f("m1_linearDamping", linearDamping), f("m1_angularDamping", angularDamping);
        f("m1_bouyancyForce", buoyancy), f("m1_pushDistance", pushDistance);
        f("m1_cameraLc", cameraPlace), f("m1_allowSubmergedCamera", allowSubmergedCamera), f("m1_cameraFloatDistance", cameraFloatDistance);
        f("m1_carThrust", carThrust), f("m1_carTurn", carTurn);
        f("m1_enterSound", enterSound), f("m1_exitSound", exitSound);
        f("m1_immersedMsgFreq", immersedFrequency);
        f("m1_allowSinking", allowSinking), f("m1_neverSinkFlags", neverSinkFlags), f("m1_sinkDepth", sinkDepth);
        f("m1_enterMsgs", enter), f("m1_exitMsgs", exit), f("m1_immersedMsgs", immersed);
        f("m1_attachPid", attached), f("m1_attachPackCheckDelay", checkDelay);
        f("pidSplash", splash), f("m1_clampFxToSurface", clampToSurface);
    }
};

class Liquid final : public world::Func, public Basin {
public:
    using Func::Func;

    void load(world::Fields& f) override { f("m0_enterMsgs", enter_), f("m0_exitMsgs", exit_), f("m0_immersedMsgs", immersed_); }

    physics::Answer contact(const physics::Contact& contact) override {  // 0x101f80
        const world::Ref<Pack> other = contact.other->pack->owner;
        const auto* sinks = other->notes.find<world::CanSink>();
        const bool sinking = sinks && sinks->on;
        if (world.setup.rules.overdrive()) {
            // PS2 0x2be6f0, HD 0xff0f8: only whole things, once however many of their shapes touch. What can sink never counts
            // as inside, and nothing puts out fires here.
            if (!other->isRoot()) return physics::Answer::Stop;
            if (data().allowSinking && sinking && !(data().neverSinkFlags && other->kind() == 8 && other->find("rh_flagRunner"))) {
                if (depthOf(*other) > data().sinkDepth) other->standAside(true);
                return physics::Answer::Stop;
            }
            const auto same = [&](const auto& p) { return p.get() == other.get(); };
            if (sinking || std::any_of(touched_.begin(), touched_.end(), same)) return physics::Answer::Stop;
            touched_.push_back(other.get());
            return physics::Answer::Stop;
        }
        if (!other->active) return physics::Answer::Stop;
        if (world::marked<world::IsBurning>(other->notes)) putOut(*other);
        if (data().allowSinking && sinking && !(data().neverSinkFlags && other->kind() == 8 && other->find("rh_flagRunner"))) {
            if (depthOf(*other) > data().sinkDepth) other->standAside(true);
            return physics::Answer::Stop;
        }
        touched_.push_back(other.get());
        return physics::Answer::Stop;
    }

    void step() override {  // 0x1022c0
        for (size_t i = inside_.size(); i-- > 0;) {
            const Pack* pack = inside_[i].pack.get();
            if (!pack || !pack->active) {
                inside_.erase(inside_.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            // Xbox keeps an entry in each list for every shape in contact.
            const auto still = std::find_if(touched_.begin(), touched_.end(), [&](const auto& t) { return t.get() == pack; });
            if (still == touched_.end()) leaves(i);
            else touched_.erase(still);
        }
        for (size_t i = 0; i < touched_.size(); i++)
            if (const world::Ref<Pack> pack = touched_[i].get(); pack && pack->active) enters(*pack);
        touched_.clear();
        carry();
    }

    void state(world::StateHash& h) const override {
        Func::state(h);
        for (const Inside& i : inside_) h.add(i.pack), h.add(i.effect);
        for (const auto& t : touched_) h.add(t);
        h.add(last_);
        if (world.setup.rules.overdrive()) h.add(entered_);
    }
    void drop() override {
        Func::drop();
        inside_.clear(), touched_.clear();
    }

    std::vector<world::Weak<Pack>> inside() const override {
        std::vector<world::Weak<Pack>> out;
        for (const Inside& i : inside_) out.push_back(i.pack);
        return out;
    }
    double depthOf(const Pack& pack) const override {  // 0xcc400
        const physics::Box& box = boxOf(pack.root());
        const V3 middle = point(pack.root().place(), box.centre);
        return static_cast<double>(data().pushDistance) + worldPoint().z - (static_cast<double>(middle.z) - box.half.z);
    }

private:
    struct Inside {
        world::Weak<Pack> pack, effect;
    };

    const LiquidShared& data() const { return static_cast<const LiquidShared&>(*shared); }
    void say(world::MessageList& common, world::MessageList& mine, Pack& pack, const world::Delivery& delivery) {
        world.send(common, this, &pack.root(), &delivery);
        world.send(mine, this, &pack.root(), &delivery);
    }
    void sound(const world::Ref<world::Object>& which, const Pack& at) {
        if (const auto* one = dynamic_cast<const world::Resource*>(which.get())) world.hear(*this, {&one->data, at.root().place().position, {}});
    }
    LiquidShared& own() { return static_cast<LiquidShared&>(*shared); }

    void enters(Pack& pack) {  // 0x101db0
        if (world.setup.rules.overdrive()) {  // PS2 0x2bd590: no sound, nothing hung on, and a message at most every eighth of a second
            inside_.push_back({&pack, {}});
            if (!(entered_ + 0.125f < world.time())) return;
            entered_ = world.time();
            say(own().enter, enter_, pack, {pack.root().place(), pack.root().speed()});
            return;
        }
        sound(data().enterSound, pack);
        Inside in{&pack, {}};
        if (pack.kind() == 6)
            if (const world::Ref<Pack> made = throwBatch(world, data().attached, pack.root().place(), pack.root().speed())) {
                made->attachLater(pack.root(), {});
                in.effect = made.get();
            }
        inside_.push_back(in);
        say(own().enter, enter_, pack, {pack.root().place(), pack.root().speed()});
    }

    void leaves(size_t index) {  // 0x101800
        const world::Ref<Pack> pack = inside_[index].pack.get();
        if (!world.setup.rules.overdrive()) sound(data().exitSound, *pack);  // PS2 0x2bd970
        say(own().exit, exit_, *pack, {pack->root().place(), pack->root().speed()});
        if (const world::Ref<Pack> effect = inside_[index].effect.get(); effect && effect->active) {
            effect->detachLater(true);
            effect->setDamage(5);
        }
        inside_.erase(inside_.begin() + static_cast<std::ptrdiff_t>(index));
    }

    void carry() {  // 0x100b30
        // Ours: Boss Bash is the later versions' alone, where no car swims, and nearly all of it is a sea a hand deep with the ground below. Swimming there
        // would be gliding over the ground without wheels, half as fast again as they drive
        const bool shallow = world::inArena(world, "SP4");
        const bool often = (static_cast<double>(world.time()) - last_) * data().immersedFrequency > 1.0;
        for (size_t i = inside_.size(); i-- > 0;) {
            const world::Ref<Pack> pack = inside_[i].pack.get();
            if (!data().allowSubmergedCamera) floatCamera(*pack);
            if (!pack->active) continue;
            // PS2 0x2bdb50 and HD 0xffe40 move the camera, make splashes and draw lines beside what moves.
            // Xbox also damps the body, takes control of the car, sprays drops and sends `immersed`, whose messages make rings.
            const bool later = world.setup.rules.overdrive();
            if (!later && !shallow) {
                swim(*pack);
                if (pack->kind() == 6) drive(*pack);
            }
            const f32 top = 0.875 + worldPlace().position.z;
            const V3& speed = pack->root().speed().linear;
            const physics::Box box = boxAtRest(*pack);
            const V3 middle = point(pack->root().place(), box.centre);
            const bool large = sizeOf(*pack) > 1.25f;
            const f32 above = static_cast<double>(middle.z) - top;
            bool now = false;
            if (!large && above < 0.0f && static_cast<double>(world.stepLength()) * speed.z < above && !data().splash.empty() && squared(speed) >= 256.0) {
                now = true;
                splash({middle.x, middle.y, data().clampToSurface ? top : middle.z}, speed, box.half);
            }
            if (later) {
                if (speed.x * speed.x + speed.y * speed.y > 36.0) world.bursts.wake(pack->root(), top);
                continue;
            }
            if (!(world.ticks() & 7) && large && speed.x * speed.x + speed.y * speed.y >= 100.0 &&
                (!data().clampToSurface || box.half.z * 0.875 > std::abs(static_cast<double>(above)))) {
                now = !(world.ticks() & 0xf);
                spray({middle.x, middle.y, data().clampToSurface ? top : middle.z}, speed, box.half);
            }
            if (!often && !now) continue;
            last_ = world.time();
            world::Delivery delivery{{middle, worldPlace().turn}, {}};
            if (data().clampToSurface) delivery.place.position.z = top - 0.875;
            say(own().immersed, immersed_, *pack, delivery);
        }
    }

    void floatCamera(const Pack& pack) {  // 0x100200
        world::Camera* camera = world.cameraOf(&pack);
        if (!camera) return;
        const double least = static_cast<double>(data().cameraFloatDistance) + worldPoint().z;
        for (f32* z : {&camera->wanted.z, &camera->place.position.z, &camera->lookAt.z})
            if (least > *z) *z = least;
    }

    void swim(Pack& pack) {  // 0x1003c0
        physics::Frame& root = *pack.root().body;
        const physics::FrameData& body = physics::wholeBody(root);
        const double half = boxAtRest(pack).half.z;
        const f32 under = std::max(((static_cast<double>(data().pushDistance) + worldPoint().z - root.pose.position.z) + half) / (half + half), 0.0);
        physics::Motion force;
        for (int i = 0; i < 3; i++) {
            force.linear[i] = -(root.speed.linear[i] * data().linearDamping[i]);
            force.angular[i] = -(root.speed.angular[i] * data().angularDamping[i]);
        }
        force.linear.z = static_cast<double>(force.linear.z) + data().buoyancy;
        for (int i = 0; i < 3; i++) {
            force.linear[i] = f32(force.linear[i] * under) * body.bundledMass;
            force.angular[i] = f32(force.angular[i] * under) * body.bundledInertia;
        }
        world.space->push(root, force);
    }

    void drive(Pack& pack) {  // 0x1005c0
        physics::Frame& root = *pack.root().body;
        const physics::FrameData& body = physics::wholeBody(root);
        const Wishes wishes = wishesOf(pack);
        using Control = physics::CarControl;
        if (Car* car = carOf(pack)) car->takeOver(0.1f, 2, Control::kNoMarks | Control::kHolds | Control::kDisableFlightStabilizer);
        turnUp(*world.space, root, {0, 0, 1}, 5);
        const V3 ahead = physics::axisX(root.pose.turn);
        // Only along the ground, however it lies
        const double thrust = wishes.thrust;
        physics::Motion force;
        force.linear.x = static_cast<double>(f32(ahead.x * thrust * data().carThrust)) * body.bundledMass;
        force.linear.y = ahead.y * thrust * data().carThrust * body.bundledMass;
        force.angular.z = static_cast<double>(f32(static_cast<double>(wishes.turn) * data().carTurn)) * body.bundledInertia;
        world.space->push(root, force);
    }

    // The way it goes, across it, and up
    static physics::Axes along(const V3& speed) {
        physics::Axes out;
        out[0] = speed, out[2] = {0, 0, 1};
        physics::straighten(out, 2, 0);
        return out;
    }
    static double reach(const V3& axis, const V3& half) {
        return std::abs(static_cast<double>(half.z) * axis.z) + std::abs(static_cast<double>(half.y) * axis.y) + std::abs(static_cast<double>(half.x) * axis.x);
    }

    // It falls in
    void splash(const V3& place, const V3& speed, const V3& half) {
        const physics::Axes axes = along(speed);
        const f32 length = reach(axes[0], half), width = reach(axes[1], half);
        const auto ring = [&](int count, float apart, float out, float up) {
            std::vector<Particle> particles;
            for (int i = 0; i < count; i++) {
                const double angle = static_cast<double>(3.14159274f) - (aside(world.random) + i) * apart;
                const f32 c = physics::cosine(angle), s = physics::sine(angle);
                particles.push_back({fromAxes(axes, {static_cast<double>(c) * length, static_cast<double>(s) * width, 0}),
                                     fromAxes(axes, {static_cast<double>(c) * out, static_cast<double>(s) * out, up})});
            }
            return particles;
        };
        const world::Ref<Pack> made = burst(world, data().splash, place, ring(16, 0.392699093f, 4, 6));
        fill(made.get(), 1, ring(6, 1.04719758f, 1.5f, 8));
    }
    // It goes through it
    void spray(const V3& place, const V3& speed, const V3& half) {
        const physics::Axes axes = along(speed);
        const f32 length = reach(axes[0], half), width = reach(axes[1], half);
        constexpr float kPart = 1.52592547e-05f;  // of a random number: 0 to 0.5
        std::vector<Particle> particles;
        double side = 1;
        for (int i = 0; i < 8; i++, side = -side) {
            V3 out, at;
            out.x = world.random.next() * static_cast<double>(0.00011444441f);
            out.y = (world.random.next() * static_cast<double>(kPart) + 0.5) * side * 5.0;
            out.z = (world.random.next() * static_cast<double>(kPart) + 0.5) * 4.0;
            at.y = (world.random.next() * static_cast<double>(kPart) + 0.5) * side * width;
            at.x = world.random.next() * static_cast<double>(length) * static_cast<double>(3.05185094e-05f);
            particles.push_back({fromAxes(axes, at), fromAxes(axes, out)});
        }
        burst(world, data().splash, place, particles);
    }

    world::MessageList enter_, exit_, immersed_;     // +14, +1c, +24
    std::vector<Inside> inside_;                     // +2c
    std::vector<world::Weak<Pack>> touched_;         // +30: in this step, once for each contact
    float last_ = 0;                                 // +34: when it last sent `immersed`
    float entered_ = 0;                              // PS2 +48: when it last sent `enter`
};

}  // namespace

// The later graveyard keeps the visible water but drops its behaviour.
// Put the original response on the water frame before activation.
void graveyardLiquid(world::Pack& water) {
    world::Ref<LiquidShared> data = new LiquidShared(water.world);
    data->made = world::findFuncClass("jh_Liquid");
    data->name = "rtf_jh_Liquid";
    data->place.position.z = 10;
    data->stepList = 3;
    data->contactOrder = 1;
    data->allowSubmergedCamera = true;
    data->cameraFloatDistance = 5;
    data->carThrust = 5;
    data->carTurn = 0.5f;
    data->allowSinking = true;
    data->neverSinkFlags = true;
    data->sinkDepth = 0.75f;
    data->attached = "jh_Splasher";
    data->splash = "jh_TR_SplashSprite";
    world::Ref<world::Func> f = new Liquid(water.world);
    f->shared = data;
    f->frame = &water.root();
    water.funcs.push_back(f);
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Liquid, rerun::funcs::LiquidShared, rerun::funcs::Liquid);
}
