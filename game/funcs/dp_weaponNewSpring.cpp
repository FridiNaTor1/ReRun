// The spring: throws its car up and ahead; whoever is below when it comes down gets flat
#include <cmath>
#include <limits>

#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/flatten.h"
#include "funcs/later_aim.h"
#include "funcs/moves.h"
#include "funcs/pull.h"
#include "funcs/throw.h"
#include "funcs/weapon.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

using physics::CarControl;
using physics::f32;
using physics::V3;

constexpr V3 kPressed{1, 1, 0.1f};

struct SpringShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    int uses = 5;                                     // +60
    float speed = 10, distance = 20, weight = 2;      // +64 to +6c: over the ground; how far it goes; its weight in the air once more
    float turning = 6.2831855f;                       // +70: nothing reads it
    world::Ref<world::Object> boing, lands, bangs;    // +74, +7c, +84
    std::string explosion;                            // +8c
    world::MessageList jumps, landed, flattened;
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        if (f.has("m1_jumpVelocity")) {
            float angle = 0, delay = 0, acceleration = 0;
            bool pounces = false;
            V3 offset;
            f("m1_jumpVelocity", speed), f("m1_jumpAngle", angle), f("m1_jumpDelay", delay);
            f("m1_jumpMsgs", jumps), f("m1_landMsgs", landed), f("m1_flattenMsgs", flattened);
            f("m1_allowPounce", pounces), f("m1_pounceAccel", acceleration), f("m1_pounceOffset", offset);
            uses = 8;
            stepList = 1;
            return;
        }
        f("m_l1_maxUses", uses), f("m_l1_airSpeed", speed), f("m_l1_LaunchDistance", distance), f("m_l1_gravityScale", weight), f("m_l1_angularSpeed", turning);
        f("m_l1_soundBoing", boing), f("m_l1_soundHitNormal", lands), f("m_l1_soundHitWorld", bangs), f("m_l1_explosionPack", explosion);
        if (world.setup.rules.overdrive()) {
            uses = 8, nearest = 0, farthest = 32, aims = true;
            aside = above = 0x1.bb67aep+0f, tolerance = 48;
        }
        stepList = 1, contactOrder = 3;  // 0x9f81e
    }
};

class Spring final : public Weapon {
public:
    using Weapon::Weapon;

    bool inFlight() const { return state_ == Rises; }
    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(data().uses)}; }  // 0x9f550
    int killLine() override { return 0x103; }                                                                          // 0x9f570

    // 0x9fd40
    void packActive(bool active) override {
        if (active) begin();
        else letGo();
        Weapon::packActive(active);
    }
    void linksChanged() override {
        begin();
        Weapon::linksChanged();
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xa0470
        if (message.kind == world::MessageKind::SetSwitch) {
            if (static_cast<const world::SetSwitch&>(message).value == 1) {
                const bool may = standsOnGround(*pack()->rootPack()) && !empty_;
                if (world.setup.rules.overdrive()) {  // PS2 0x31be80: from any ground, and only the jump itself turns it on
                    if (may) springUp();
                    return;
                }
                if (may && state_ == Ready) {
                    jump();
                    world.after(10, {ends, this, 0});
                }
            }
        } else if (message.kind == world::MessageKind::Damage) {
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!hurt_) hurt_ = state == 4 || state == 2;
            else if (state == 0) hurt_ = false;
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        if (world.setup.rules.overdrive()) return physics::Answer::Go;
        if (contact.otherShape->byte(0x0f) & 0x10 || hurt_) return physics::Answer::Go;
        world::Pack &whom = *contact.other->owner->pack->rootPack(), &car = *pack()->rootPack();
        if (state_ == Falls) {
            if (whom.kind() == 6) {
                flatten(whom, {0, 0, -1}, 3, &car, this, 0x28);
                world.shakePad(&whom, 0.7f, 0.7f, 0.25f, 9);
                hear(data().lands, whom.root().place().position);
            }
            if (--left_ < 1 && !empty_) {
                empty_ = true;
                foldAway(*pack(), 0.5, {[](world::World&, Object* self, int) {  // 0x9f530
                                            const Spring& spring = *static_cast<Spring*>(self);
                                            if (!spring.packInactive && spring.pack() && spring.pack()->active) spring.pack()->detachLater(true);
                                        },
                                        this, 0});
            }
            end();
            banged_ = false;
        } else if (world::Pack& own = *contact.frame->owner->pack; &own != pack()) {
            const bool stands = physics::jointOf(*whom.root().body).kind() == physics::JointKind::Rigid;
            if (!banged_ && own.rootPack() == &car && (stands || whom.kind() == 6)) banged_ = true, bang(car);
            return physics::Answer::Go;
        }
        return physics::Answer::Stop;
    }

    void step() override {  // 0x9ff80
        if (!begun_) return;
        if (world.setup.rules.overdrive()) {  // PS2 0x31bb20
            if (state_ != Rises) return;
            if (world.time() < since_ + 0.5 || !standsOnGround(*pack()->rootPack())) {
                // Out it goes, up to eight times as long, and it stays so until the car is down again
                physics::SoftBody& body = world.space->softBodies().force(*pack()->root().body);
                swell(body, 2, 8, 0);
                body.grow({1, 1, 8});
                return;
            }
            go(Ready);
            if (--left_ < 1) {
                empty_ = true;
                pack()->detachLater(true);
            } else turn(Switch::Off);
            return;
        }
        if (pressed_) {  // 0x9f4c0
            physics::SoftBody& body = world.space->softBodies().force(*pack()->root().body);
            swing(body, 0.25, 1, 7);
            body.grow(kPressed);
        }
        if (state_ == Ready) return;
        world::Pack& car = *pack()->rootPack();
        if (!counts_) counts_ = true, since_ = world.time(), until_ = static_cast<float>(static_cast<double>(world.time()) + 0.5);
        if (!heavy_) heavy_ = until_ < (now_ = world.time());
        if (heavy_) {  // 0x9f650
            const V3 pull = world.gravity() * static_cast<double>(data().weight);
            world.space->push(*car.root().body, physics::Motion{pull * static_cast<double>(physics::wholeBody(*car.root().body).bundledMass), {}});
            if (state_ != Falls && car.root().speed().linear.z < -1.0) go(Falls);
        }
        if (state_ == Falls && standsOnGround(car)) end();
    }

    void drop() override {
        Weapon::drop();
        car_ = {};
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(begun_), h.add(pressed_), h.add(empty_), h.add(hurt_), h.add(banged_), h.add(bangsAgain_), h.add(left_), h.add(static_cast<uint8_t>(state_));
        h.add(counts_), h.add(heavy_), h.add(until_), h.add(since_), h.add(now_), h.add(car_);
    }

private:
    enum State : uint8_t { Ready, Rises, Falls };
    const SpringShared& data() const { return static_cast<const SpringShared&>(*shared); }
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
    }

    void go(State to) {  // 0x9f350, 0x9fc88, 0xa00db
        state_ = to;
        counts_ = heavy_ = false;
        until_ = 1000000, since_ = now_ = 0;
    }

    void begin() {  // 0x9fc70
        if (begun_ || pack()->isRoot()) return;
        begun_ = true;
        left_ = data().uses;
        go(Ready);
        pressed_ = banged_ = true;
        aside();
        const world::Ref<world::Pack> car = pack()->rootPack();
        letGo();
        car_ = car;
        if (!world.setup.rules.overdrive()) listenTo(*car, true);
        comeOut(*pack());
    }

    void letGo() {
        if (!car_) return;
        if (!world.setup.rules.overdrive()) listenTo(*car_, false);
        car_ = {};
    }

    void aside() {  // 0x9f3b0
        if (!packInactive) pack()->standAside(true);
    }

    // PS2 0x31be80 calls the same throw as a stunt, without setting the stunt flag.
    // The shield contact on the car supplies the blow. A landing consumes one use (0x31bb20).
    void springUp() {
        auto* driver = carOf(*pack()->rootPack());
        if (!driver) return;
        go(Rises);
        since_ = world.time();
        const auto& pose = driver->pack()->root().place();
        V3 way = axisX(pose.turn);
        if (const auto* at = target()) {
            V3 direct = at->middle() - pose.position;
            normalize(direct);
            way = notFarFrom(way, direct);
        }
        driver->throwOver(way * 2, 0.875, 0.5, false);  // it stays level
        driver->protect(2.5);  // HD 0x17e23c
        hear(data().boing, pose.position);
        world.send(static_cast<SpringShared&>(*shared).jumps, this, frame.get());
        turn(Switch::On);
    }

    void jump() {  // 0xa00b0
        world::Pack& car = *pack()->rootPack();
        world::Frame& root = car.root();
        go(Rises);
        // 0x9f3d0: it springs up, and half a second later it can be touched
        world.after(0.5, {[](world::World&, Object* own, int) { static_cast<world::Pack*>(own)->standAside(false); }, pack(), 0});  // 0x9f390
        pressed_ = false;
        physics::SoftBody& body = world.space->softBodies().force(*pack()->root().body);
        swing(body, 0.25, 0.05f, 7);
        body.scale(kPressed);
        hear(data().boing, root.place().position);

        // So fast over the ground, and up so that it is back at the same height after that way
        const physics::Pose from = root.place();
        const V3 ahead = axisX(from.turn);
        const double far = data().distance, fast = data().speed;
        const f32 up = ahead.z * far;
        const V3 to{ahead.x * far + from.position.x, ahead.y * far + from.position.y, static_cast<double>(up) + from.position.z};
        const double x = static_cast<double>(to.x) - from.position.x, y = static_cast<double>(to.y) - from.position.y, z = static_cast<double>(to.z) - from.position.z;
        const f32 seconds = std::sqrt(x * x + y * y) / fast;
        const double each = 1.0 / seconds;
        const f32 rises = each * z - world.gravity().z * static_cast<double>(seconds) * 0.5;
        V3 way{x, y, 0};
        normalize(way);
        way = {way.x * fast, way.y * fast, rises};
        // It turns towards level, its front 15 degrees down
        V3 flat{ahead.x, ahead.y, 0};
        normalize(flat);
        physics::Q4 level = physics::bringXY(flat, world.up());
        turnAbout(level, 1, 0.261799395f);
        const V3 turning = axisAngle(turnOver(from.turn, level)) * (static_cast<double>(f32(each)) * 0.3f);
        // And keeps the speed that it had, all of it ahead
        const V3 own = rotateBack(from.turn, root.speed().linear);
        const f32 had = std::sqrt(own.x * own.x + own.y * own.y + own.z * own.z), hadUp = ahead.z * had;
        way = {ahead.x * had + way.x, ahead.y * had + way.y, static_cast<double>(hadUp) + way.z};
        throwWith(car, {way, turning}, 5);
        car.notes.get<world::CanJump>().on = true;
        world.after(static_cast<float>(seconds * 0.5), {[](world::World&, Object* it, int) { static_cast<world::Pack*>(it)->notes.remove<world::CanJump>(); }, &car, 0});  // 0x9fea0
        if (Car* it = carOf(car)) it->takeOver(static_cast<float>(seconds.value()), 2, CarControl::kStiff | CarControl::kEndsOnGround);
    }

    static void ends(world::World&, Object* self, int) { static_cast<Spring*>(self)->end(); }
    void end() {  // 0x9ff20
        if (packInactive) return;
        world.forget(this, ends);
        pressed_ = true;
        world.after(1, {[](world::World&, Object* self, int) { static_cast<Spring*>(self)->aside(); }, this, 0});  // 0x9f480
        pack()->rootPack()->notes.remove<world::CanJump>();
        go(Ready);
    }

    void bang(world::Pack& car) {  // 0x9f990
        if (world.time() < bangsAgain_) return;
        world.shakePad(&car, 0.5f, 0.5f, 0.25f, 7);
        bangsAgain_ = static_cast<float>(static_cast<double>(world.time()) + 0.25);
        const world::Ref<world::Pack> made = world.makeBatch(data().explosion);
        if (!made) return;
        hear(data().bangs, worldPoint());
        if (auto* explosion = dynamic_cast<Explosion*>(made->find("jh_Explosion"))) explosion->by = &car, explosion->weapon = this;
        made->setPlace(car.root().place());
        made->setSpeed({});
        made->activate();
    }

    bool begun_ = false;      // +1c
    bool pressed_ = true;     // +1e: it is held down
    bool empty_ = false;      // +1f
    bool hurt_ = false;       // +20: its car is frozen, shrunk or worse
    bool banged_ = true;      // +21: the car ran into something since it last came down
    float bangsAgain_ = 0;    // +24
    int left_ = 0;            // +28
    State state_ = Ready;     // +2c
    bool counts_ = false, heavy_ = false;      // +30, +31: half a second after its jump the car gets heavier
    float until_ = 1000000, since_ = 0, now_ = 0;  // +34 to +3c
    world::Ref<world::Pack> car_;              // +40: whose contacts it hears of
};

}  // namespace

bool springInFlight(const world::Pack& car) {
    for (const auto& child : car.children)
        for (const auto& func : child->funcs)
            if (const auto* spring = dynamic_cast<const Spring*>(func.get())) return spring->inFlight();
    return false;
}

}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponNewSpring, rerun::funcs::SpringShared, rerun::funcs::Spring);
}
