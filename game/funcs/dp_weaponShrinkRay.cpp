// The shrink ray: a ray that nobody sees as a body, but it is one, that wags in front of the car. Whom it meets is broken, gets small, drives at half
// its speed, may be driven over, and grows again.
#include <cmath>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/marks.h"
#include "funcs/moves.h"
#include "funcs/planner.h"
#include "funcs/pull.h"
#include "funcs/ray.h"
#include "funcs/switches.h"
#include "funcs/weapon.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"

namespace rerun::funcs {
namespace {

using physics::f32;
using physics::SoftBody;
using physics::V3;

constexpr float kNever = 1e6f;
constexpr float kRingLasts = 0.375f, kRingSpeed = 28;
// PS2 0x286020, HD 0x6a7f8: whatever the file says
constexpr float kLaterSize = 0.325f, kLaterTime = 5, kLaterTimeOfStanding = 2.5f;

struct RayShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    int32_t uses = 5;                                             // +74
    float activeTime = 2, shrinkTime = 10;                        // +78, +7c
    world::Ref<world::Object> shrinks, grows, on, off, misfires;  // +80, +88, +90, +98, +a0
    V3 size{0.5, 0.5, 0.5};                                       // +a8
    world::Ref<world::Object> texture;                            // +b4

    // Loaded, but nothing reads them (+60, +68, +70)
    std::string rayLeft, rayRight;
    float raySpeed = 0;

    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1ShrinkRay0", rayLeft), f("m1ShrinkRay1", rayRight), f("m1RaySpeed", raySpeed);
        f("m1MaxUses", uses), f("m1ActiveTime", activeTime), f("m1ShrinkTime", shrinkTime);
        f("m1ShrinkSound", shrinks), f("m1UnShrinkSound", grows), f("m1TurnOnSound", on), f("m1TurnOffSound", off), f("m1MissfireSound", misfires);
        f("m1ShrinkScale", size), f("rayTexture", texture);
    }
};

class ShrinkRay final : public Weapon {
public:
    using Weapon::Weapon;

    void restoreAmmo(float value) override { left_ = static_cast<decltype(left_)>(value); }
    int32_t capacity() const { return world.setup.rules.overdrive() ? 6 : data().uses; }  // PS2 0x285560, HD 0x6a6a8: whatever the file says
    Ammo ammo() const override { return {Ammo::Count, static_cast<float>(left_), static_cast<float>(capacity())}; }
    int killLine() override { return 0x105; }  // 0x9cd50

    void packActive(bool active) override {
        if (!active) ended_ = true, meets_ = nullptr;  // 0x9d390
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x9eeb0
        if (message.kind == world::MessageKind::SetSwitch) {
            if (!ended_ && static_cast<const world::SetSwitch&>(message).value == 1) {
                if (!busy_) {
                    until_ = static_cast<float>(static_cast<double>(world.time()) + data().activeTime);
                    busy_ = shines_ = true;
                    hear(data().on);
                    switchSlot(*pack(), 9, true);
                    pack()->standAside(false);  // 0x9cd00
                    switchSlot(*pack()->rootPack(), 10, true);
                    return;
                }
                if (!shines_ && pack()->player) hear(data().misfires);
            }
            return;  // it is always on
        } else if (message.kind == world::MessageKind::Spawned) {
            take();
        } else if (message.kind == world::MessageKind::Damage) {
            const int state = static_cast<const world::Damage&>(message).newState;
            if (state == 4 || state == 2) until_ = static_cast<float>(static_cast<double>(world.time()) - 1.0);
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& contact) override {
        if (contact.otherShape->byte(0x0f) & 0x11 || ended_) return physics::Answer::Ignore;
        const world::Ref<world::Frame> other = contact.other->owner;
        world::Pack& whom = *other->pack->rootPack();
        if (world.setup.rules.overdrive() && (world.inhibitDamage || shielded(whom))) return physics::Answer::Stop;
        if (world.setup.rules.overdrive()) {
            if (!world.space->softBodies().bend(*whom.root().body)) return physics::Answer::Stop;
        } else if (!(whom.root().body->body->flags & physics::kMayBend)) return physics::Answer::Stop;
        meets_ = other;
        meetsUntil_ = static_cast<float>(static_cast<double>(world.time()) + 0.125);
        if (const auto* small = whom.notes.find<IsShrunk>(); small && small->on) return physics::Answer::Stop;
        if (const auto* shrinks = whom.notes.find<world::IsBeingShrunk>(); shrinks && shrinks->on) return physics::Answer::Stop;
        shrink(whom);
        burst(whom);
        return physics::Answer::Stop;
    }

    void step() override;  // 0x9e490

    void show(world::Picture& picture) const override {  // 0x9d820
        const auto* texture = dynamic_cast<const world::Resource*>(data().texture.get());
        if (!texture) return;
        for (const Ring& r : rings_)
            picture.rings.push_back({pack()->id, r.number, &texture->data, r.at, r.speed, r.since, static_cast<float>((static_cast<double>(world.time()) - r.since) * 2.6666667)});
    }
    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(taken_), h.add(busy_), h.add(ended_), h.add(folds_), h.add(shines_), h.add(until_), h.add(left_), h.add(meets_), h.add(meetsUntil_);
        for (const Ring& ring : rings_) h.add(ring.at), h.add(ring.speed), h.add(ring.since);
    }

private:
    using Shared = RayShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    // What lies between the hit and the end of it
    struct Shrunk final : world::Object {
        using Object::Object;
        world::Ref<ShrinkRay> ray;
        world::Ref<world::Pack> whom;
    };
    struct Ring {
        V3 at, speed;  // +0, +c
        float since;   // +18
        uint32_t number;  // for drawing
    };

    void hear(const world::Ref<world::Object>& sound) { hear(sound, worldPoint()); }
    void hear(const world::Ref<world::Object>& sound, const V3& at) {
        if (const auto* here = dynamic_cast<const world::Resource*>(sound.get())) world.hear(*this, {&here->data, at, {}});
    }

    void goOut() {  // 0x9ccd0
        pack()->standAside(true);
        switchSlot(*pack()->rootPack(), 10, false);
    }

    void take() {  // 0x9cf50
        if (taken_) return;
        goOut();
        left_ = capacity();
        taken_ = true;
        shines_ = busy_ = false;
        until_ = kNever;
        comeOut(*pack());
    }

    void shrink(world::Pack& whom);                    // 0x9ea00
    static void recover(ShrinkRay& ray, world::Pack& whom);  // 0x9dec0, "ShrinkRay Recover"
    void burst(const world::Pack& whom);

    bool taken_ = false;    // +1c
    bool busy_ = false;     // +1d: shines, or not yet ready again
    bool ended_ = false;    // +1e
    bool folds_ = false;    // +1f
    float until_ = 0;       // +20: it shines
    int32_t left_ = 1;      // +24
    bool shines_ = false;   // +28
    std::vector<Ring> rings_;              // +2c
    uint32_t number_ = 0;
    world::Ref<world::Frame> meets_;       // +30: turns to it
    float meetsUntil_ = 0;                 // +34
};

void ShrinkRay::step() {
    while (!rings_.empty() && static_cast<double>(rings_.front().since) + kRingLasts <= world.time()) rings_.erase(rings_.begin());
    if (shines_) {
        world.shakePad(pack(), 0, 0.5f, 0.125f, 5);
        SoftBody& body = world.space->softBodies().force(*frame->body);
        physics::Axes axes{{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}}};
        if (meets_ && world.time() < meetsUntil_) {
            axes[0] = pointBack(frame->place(), meets_->place().position);
            axes[2] = {0, 0, 1};
            straighten(axes, 0, 2);
        }
        wag(world, body, axes);
        if (!(world.ticks() & 3)) {
            const physics::Motion& own = frame->speed();
            const V3 out = rotate(frame->place().turn, axes[0]);
            const f32 y = out.y * static_cast<double>(kRingSpeed), z = out.z * static_cast<double>(kRingSpeed);
            const V3 speed{out.x * static_cast<double>(kRingSpeed) + own.linear.x, y + own.linear.y, z + own.linear.z};
            const V3 aside = cross(V3{0, 0, own.angular.z * 6.0}, out);
            rings_.push_back({worldPoint(), aside + speed, world.time(), number_++});
        }
        if (until_ < world.time()) {
            if (body.priority <= 4) body.priority = 4, body.setSpring(8, 1);
            shines_ = false;
            until_ = kNever;
            hear(data().off);
            switchSlot(*pack(), 9, false);
            goOut();
            left_--;
            if (left_ < 1 && !folds_) {
                folds_ = true;
                body.pullTo(body.points(), 8, 1);
                foldAway(*pack(), 0.5, {[](world::World&, Object* self, int) {  // 0x9d7f0
                               auto& ray = *static_cast<ShrinkRay*>(self);
                               if (ray.packInactive) return;
                               ray.ended_ = true, ray.meets_ = nullptr;
                               if (ray.pack()->active) ray.pack()->detachLater(true);
                           },
                           this, 0});
                return;
            }
            world.after(common().between, {[](world::World&, Object* self, int) {  // 0x9cae0
                                               auto& ray = *static_cast<ShrinkRay*>(self);
                                               if (!ray.packInactive) ray.busy_ = false;
                                           },
                                           this, 0});
        }
    }
    const double part = world.stepLength();
    for (Ring& ring : rings_) ring.at = {part * ring.speed.x + ring.at.x, part * ring.speed.y + ring.at.y, part * ring.speed.z + ring.at.z};
}

void ShrinkRay::shrink(world::Pack& whom) {
    if (!whom.active) return;
    world::Frame& root = whom.root();
    physics::SoftBodies& bodies = world.space->softBodies();
    const bool later = world.setup.rules.overdrive();
    if (!later) bodies.bendAsOne(*root.body);
    world.space->wake(*whom.body);
    // HD 0x6a81c, 0x6ab30 passes the ray itself. Xbox looks for
    // another weapon on the same pack.
    Func* cause = this;
    if (!world.setup.rules.overdrive())
        for (const world::Ref<Func>& func : pack()->funcs)
            if (func != this && dynamic_cast<Weapon*>(func.get())) {
                cause = func.get();
                break;
            }
    const bool bent = whom.damage == 4;
    if (bent) whom.setDamage(0);
    whom.setDamage(2, pack()->rootPack(), cause, world.setup.rules.overdrive() ? 6 : 4);  // HD 0x6ab40
    if (bent) whom.setDamage(1);
    uint32_t& cues = whom.notes.get<world::DriverCues>().bits;
    cues = (cues & ~world::DriverCues::kFellBack) | 1u << world::DriverCues::kFellBackShift | world::DriverCues::kThreatened;

    SoftBody& body = bodies.force(*root.body);
    swing(body, 0.25, 1, 2);
    const physics::JointKind joint = physics::jointOf(*root.body).kind();
    const bool stands = joint != physics::JointKind::Free && joint != physics::JointKind::FreePoint;
    // What stands gets small towards its foot, and not for long
    const physics::Box& around = boxOf(root);
    const double lowest = static_cast<double>(body.shape->centre.z) - body.shape->half.z;
    V3 about, size = data().size;
    float seconds = data().shrinkTime;
    if (later) {
        // A car too goes down to its own lowest place. Its shapes stay as large as they are, so that it still stands on its ground
        size = {kLaterSize, kLaterSize, kLaterSize};
        seconds = stands ? kLaterTimeOfStanding : kLaterTime;
        if (!stands) {
            about = {0, 0, lowest};
        } else {
            about = around.centre;
            const V3& half = body.shape->half;
            if (physics::squared(half) <= 4096.0) {
                const V3 up = rotateBack(root.place().turn, V3{0, 0, 1});
                about -= up * (std::abs(around.half.z * up.z) + std::abs(around.half.x * up.x) + std::abs(around.half.y * up.y));
            }
        }
    } else if (stands) {
        about = {around.centre.x, around.centre.y, lowest};
        seconds = 3;
    }
    const world::Ref<Shrunk> both = new Shrunk(world);
    both->ray = this, both->whom = &whom;
    pull(world, body, body.shape->growth(size, about), seconds, 1, 2, {[](world::World&, Object* o, int) {
             recover(*static_cast<Shrunk*>(o)->ray, *static_cast<Shrunk*>(o)->whom);
         },
         both, 0});
    world.after(0.5, {[](world::World&, Object* o, int) { static_cast<Shrunk*>(o)->whom->notes.get<IsShrunk>().on = true; }, both, 0});  // 0x9e360
    world.after(static_cast<float>(static_cast<double>(seconds) + 0.375), {[](world::World& w, Object* o, int) {  // 0x9e0c0
                    world::Pack& pack = *static_cast<Shrunk*>(o)->whom;
                    if (!pack.active) return;
                    if (!w.setup.rules.overdrive()) w.space->softBodies().bendAsData(*pack.root().body);
                    pack.notes.remove<IsShrunk>();
                },
                both, 0});
    if (!stands && !later) {
        world.space->restore(*root.body);
        world.space->resize(*root.body, data().size);
    }
    whom.notes.get<world::IsBeingShrunk>().on = true;
    whom.notes.get<world::CannotPickUp>().on = true;
    whom.notes.get<world::CannotPickUpFlags>().on = true;
    if (Car* car = carOf(whom)) car->takeOver(kNever, 2, 0, 0.5);
    hear(data().shrinks, root.place().position);
    world.shakePad(pack()->rootPack(), 0, 0.5f, 0.25f, 8);
}

void ShrinkRay::recover(ShrinkRay& ray, world::Pack& whom) {
    if (!whom.active) return;
    const auto* small = whom.notes.find<IsShrunk>();
    if (!small || !small->on) return;
    world::World& world = ray.world;
    ray.hear(ray.data().grows, whom.root().place().position);
    throwUpright(whom.root(), false);
    if (Car* car = carOf(whom)) car->takeOver(0, 2, 0);  // 0x95690
    if (world::Pack* own = ray.pack()) world.shakePad(own->rootPack(), 0.4f, 0.1f, 0.25f, 7);  // the empty ray may be gone
    whom.notes.remove<world::IsBeingShrunk>();
    whom.notes.remove<world::CannotPickUp>();
    whom.notes.remove<world::CannotPickUpFlags>();
    if (!world.setup.rules.overdrive()) world.space->restore(*whom.root().body);
    whom.setDamage(0);
}

// Eight rings fly off along the car, to and fro
void ShrinkRay::burst(const world::Pack& whom) {
    const V3 from = whom.root().place().position, ahead = axisX(whom.root().place().turn), own = whom.root().speed().linear;
    const double part = world.stepLength();
    for (int i = 0; i < 8; i++) {
        const double by = aside(world.random);
        const f32 y = ahead.y * by, z = ahead.z * by;
        const f32 fastY = y * 12.0, fastZ = z * 12.0;
        Ring ring{{}, {ahead.x * by * 12.0 + own.x, static_cast<double>(fastY) + own.y, static_cast<double>(fastZ) + own.z}, world.time(), number_++};
        const f32 alongY = part * ring.speed.y, alongZ = part * ring.speed.z;
        ring.at = {part * ring.speed.x + from.x, static_cast<double>(alongY) + from.y, static_cast<double>(alongZ) + from.z};
        rings_.push_back(ring);
    }
}

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(dp_weaponShrinkRay, rerun::funcs::RayShared, rerun::funcs::ShrinkRay);
}
