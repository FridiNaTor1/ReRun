// The lightning gun of the later versions: as long as the trigger is held it strikes all before it, five at most and any number of cars, throws them a little
// and gives them a shock; one bolt goes from each to the next. Its files also have a lethal shot. No message ever asks for that one, in neither version
// (2e9e00, 2e9ed0 always with 0), so it is not here. Addresses of the HD version
#include <algorithm>
#include <cmath>
#include <vector>

#include "funcs/arena.h"
#include "funcs/electric_shock.h"
#include "funcs/match_parts.h"
#include "funcs/pull.h"
#include "funcs/weapon.h"
#include "physics/constraints.h"
#include "physics/simulation.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/noise.h"
#include "world/picture.h"

namespace rerun::funcs {
namespace {

using physics::V3;

constexpr float kStock = 16;           // 0x175da0: seconds, whatever the files say
constexpr float kAny = 6.103702e-05f;  // a random number times this is 0 to 2
constexpr size_t kMost = 5;
constexpr double kBefore = 0.0078125;

struct LightningShared final : Weapon::Shared {
    using Weapon::Shared::Shared;
    float stock = 20, least = 0.5f, cost = 1;       // +a0, +a4, +ac
    world::Ref<world::Object> texture;              // +b4
    std::string shock;                              // +c4
    world::MessageList on, off;                     // +dc, +124
    float length = 20;                              // +1fc
    int32_t pieces = 8;                             // +200
    V3 scatter;                                     // +204
    float width = 0.1f;                             // +214
    float push = 0.5f, up = 5, tilt = 5, highest = 0.25f;  // +22c, +230, +238, +234
    // Nobody reads these, or only the lethal shot
    std::string lethalShock, cinder;
    float lethalLeast = 1, lethalCost = 1, lethalWidth = 0, sparkWidth = 0, lethalForce = 1;
    world::Ref<world::Object> lethalTexture;
    world::MessageList lethalOn, lethalOff;
    int32_t fingers = 3;
    V3 sparks;
    void load(world::Fields& f) override {
        Weapon::Shared::load(f);
        f("m1_startAmmo", stock), f("m1_minOnTime", least), f("m1_minLethalOnTime", lethalLeast), f("m1_shotCostScale", cost), f("m1_lethalShotCostScale", lethalCost);
        f("m1_boltTexture", texture), f("m1_lethalBoltTexture", lethalTexture), f("m1_shockFxPid", shock), f("m1_lethalShockFxPid", lethalShock), f("m1_cinderFxPid", cinder);
        f("m1_onMsgs", on), f("m1_offMsgs", off), f("m1_lethalOnMsgs", lethalOn), f("m1_lethalOffMsgs", lethalOff), f("m1_boltLength", length);
        f("m1_boltTesselation", pieces), f("m1_boltScatterR", scatter), f("m1_maxFingers", fingers), f("m1_boltWidth", width), f("m1_lethalBoltWidth", lethalWidth);
        f("m1_sparkWidth", sparkWidth), f("m1_sparkScatterR", sparks), f("m1_victimPush", push), f("m1_victimPopup", up), f("m1_victimMaxPopup", highest);
        f("m1_victimTilt", tilt), f("m1_victimLethalForceScale", lethalForce);
        stock = kStock;
        stepList = 1, contactOrder = 1, drawsOnScreen = true;
    }
    void drop() override {
        for (world::MessageList* list : {&on, &off, &lethalOn, &lethalOff}) list->clear();
        Weapon::Shared::drop();
    }
};

class LightningGun final : public Weapon {
public:
    using Weapon::Weapon;

    void drop() override {
        // Each shock also watches its gun. Release the pair even if the
        // match ends before the next step can remove the struck target.
        struck_.clear();
        Weapon::drop();
    }

    void restoreAmmo(float value) override { left_ = value; }
    Ammo ammo() const override { return {Ammo::Time, ready_ ? left_ : 0, data().stock}; }  // 0x177bc0

    void packActive(bool active) override {  // 0x175e1c
        ready_ = active;
        if (active) {
            left_ = kStock;
            fires_ = stops_ = broken_ = false;
            began_ = 0;
            if (physics::SoftBody* body = world.space->softBodies().bend(*pack()->root().body)) body->scale({0.00390625, 0.00390625, 0.00390625}), swell(*body, 2, 7, 0);
        }
        Weapon::packActive(active);
    }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0x175bc4
        if (message.kind == world::MessageKind::SetSwitch) {
            if (!ready_) return;
            const int to = static_cast<const world::SetSwitch&>(message).value;
            if (to == 1) start();
            else if (to == 0) stop();
        } else if (message.kind == world::MessageKind::Damage) {
            if (!ready_) return;
            const int state = static_cast<const world::Damage&>(message).newState;
            if (!broken_) broken_ = state == 2 || state == 3;
            else if (pack()->damage != 2 && pack()->damage != 3) broken_ = false;
        }
        Weapon::receive(message, delivery);
    }

    // What its own shape touches: a box before it
    physics::Answer contact(const physics::Contact& contact) override {
        if (!ready_) return physics::Answer::Go;
        if (!fires_ || broken_ || contact.otherShape->byte(0x0f) & 0x11) return physics::Answer::Ignore;
        world::Pack* top = contact.other->pack->owner->rootPack();
        if (top != pack()->rootPack()) strike(*top);
        return physics::Answer::Ignore;
    }

    void step() override {  // 0x1768d0
        if (!ready_ || broken_) return;
        const LightningShared& s = data();
        if (fires_) {
            if (stops_ && s.least <= static_cast<double>(world.time()) - began_) stop();
            point();
            left_ = static_cast<float>(left_ - static_cast<double>(world.stepLength()) * s.cost);
            if (left_ < 0) usedUp();
        }
        // Whom its shape has touched since the last step, and who was struck then and is still within its reach
        ends_.clear();
        for (size_t i = struck_.size(); i-- > 0;) {
            const world::Ref<world::Pack> whom = struck_[i].pack.get();
            if (!whom || !whom->active || (!struck_[i].again && !reaches(*whom))) {
                struck_.erase(struck_.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (struck_[i].again) struck_[i].again = false;
            else strike(*whom);
            const physics::Box& box = boxOf(whom->root());
            const auto any = [&](double most) { return (static_cast<double>(world.random.next()) * static_cast<double>(kAny) - 1.0) * most; };
            const double x = any(box.half.x), y = any(box.half.y);
            // The middle of the box as if it were not turned: the original does so
            ends_.push_back(whom->root().place().position + box.centre + rotate(whom->root().place().turn, V3(x, y, any(box.half.z))));
        }
        if (ends_.empty()) ends_.push_back(worldPoint() + axisX(worldPlace().turn) * (s.length * (world::noise(1, 1, world.time()) * 0.5 + 0.25)));
        // The original does this when it draws. The farthest one comes first
        const V3 from = worldPoint();
        std::ranges::stable_sort(ends_, [&](const V3& a, const V3& b) { return dot(a - from, a - from) > dot(b - from, b - from); });
    }

    void show(world::Picture& picture) const override {  // 0x177220
        const LightningShared& s = data();
        const auto* texture = dynamic_cast<const world::Resource*>(s.texture.get());
        if (!texture || !ready_ || broken_ || (!fires_ && s.least <= static_cast<double>(world.time()) - began_)) return;
        const V3 from = worldPoint();
        picture.bolts.push_back({&texture->data, from, from - frame->speed().linear * static_cast<double>(world.stepLength()), ends_, pack()->root().place().turn, s.scatter, s.pieces,
                                 s.width, 10.5f, 128, struck_.empty()});
    }

    void state(world::StateHash& h) const override {
        Weapon::state(h);
        h.add(ready_), h.add(fires_), h.add(stops_), h.add(broken_), h.add(left_), h.add(began_);
        for (const Struck& one : struck_) h.add(one.pack), h.add(one.again), h.add(one.shock);
        for (const V3& end : ends_) h.add(end);
    }

private:
    struct Struck {
        world::Weak<world::Pack> pack;
        bool again = false;
        world::Weak<world::Func> shock;
    };

    const LightningShared& data() const { return static_cast<const LightningShared&>(*shared); }
    LightningShared& lists() const { return static_cast<LightningShared&>(*shared); }

    void start() {  // 0x175ad0
        if (fires_) return;
        if (!stops_) {
            fires_ = true;
            began_ = static_cast<float>(static_cast<double>(world.time()) - kBefore);
            send(lists().on, frame.get());
        }
        stops_ = false;
    }

    void stop() {  // 0x175910: not before it has been on for its least time
        if (!fires_) return;
        stops_ = static_cast<double>(world.time()) - began_ < data().least;
        if (stops_) return;
        fires_ = false;
        send(lists().off, frame.get());
        struck_.clear();
    }

    // It turns and stretches towards the first end, and shakes
    void point() {
        physics::SoftBody* body = world.space->softBodies().bend(*frame->body);
        if (!body) return;
        const V3 way = ends_.empty() ? V3{1, 0, 0} : pointBack(pack()->root().place(), ends_.front());
        const physics::Q4 turn = physics::bringXY(way, {0, 0, 1});
        swell(*body, 4, 16, 0.375);
        std::array<V3, 3> axes{axisX(turn), axisY(turn), axisZ(turn)};
        axes[2].y = axes[2].y + ((world.ticks() >> 2 & 1) * 0.25 - 0.125);
        axes[2].z = axes[2].z + (world.ticks() >> 3 & 1) * 0.25;
        physics::SoftPoints by = body->rest({0, physics::SoftForm::Straight});
        for (V3& p : by.at) p = axes[0] * p.x + axes[1] * p.y + axes[2] * p.z - p;
        push(*body, by);
    }

    void usedUp() {  // 0x176050
        ready_ = false;
        physics::SoftBody& body = world.space->softBodies().force(*pack()->root().body);
        swell(body, 2, 6, 0.25);
        pullToSize(world, body, {0.01, 0.01, 0.01}, 0.25, 1, 4);
        world.after(0.25, {[](world::World&, Object* self, int) {  // PS2 0x2e7f30
                               auto& gun = *static_cast<LightningGun*>(self);
                               if (!gun.packInactive && gun.pack()) gun.pack()->detachLater(true);
                           },
                           this, 0});
    }

    bool reaches(const world::Pack& whom) const {
        const LightningShared& s = data();
        const V3 from = worldPoint(), at = whom.middle(), way = from - at;
        const double square = way.z * way.z + way.x * way.x + way.y * way.y;
        if (!(static_cast<double>(s.nearest) * s.nearest <= square && square <= static_cast<double>(s.farthest) * s.farthest)) return false;  // 0x13a6ec
        const V3 seen = pointBack(worldPlace(), at);
        const double side = seen.y * s.aside, up = seen.z * s.above;
        if (!(side * side + up * up <= seen.x * seen.x + s.tolerance)) return false;  // 0x13a760
        // 0x141cbc
        physics::Ray ray;
        ray.from = from;
        ray.along = whom.root().place().position - from;
        ray.length = normalizeLength(ray.along);
        ray.onlyFixed = true;
        ray.meets = {false, false, false, true};
        ray.without = whom.body.get();
        ray.later = true;
        physics::RayHit hit;
        return !world.space->ray(ray, hit);
    }

    void strike(world::Pack& whom) {  // 0x175180
        if (packInactive) return;
        const LightningShared& s = data();
        auto one = std::ranges::find_if(struck_, [&](const Struck& it) { return it.pack == &whom; });
        if (one == struck_.end()) {
            if (struck_.size() >= kMost && whom.kind() != 6 && whom.kind() != 10) return;
            struck_.push_back({&whom, true, {}});
            one = struck_.end() - 1;
        }
        one->again = true;
        const V3 from = worldPoint(), at = whom.root().place().position;
        V3 way = at - from;
        way.z = 0;
        if (dot(way, way) > 0) physics::normalize(way);
        else way = {1, 0, 0};
        const auto any = [&] { return (static_cast<double>(world.random.next()) * static_cast<double>(kAny) - 1.0) * s.tilt; };
        const double x = any(), y = any();
        const V3 turning(x, y, any()), linear(way.x * s.push, way.y * s.push, static_cast<double>(from.z) + s.highest < at.z ? 0.0f : s.up);
        physics::Frame& root = *whom.root().body;
        const physics::FrameData& whole = physics::wholeBody(root);
        root.pack->space->push(root, {linear * static_cast<double>(whole.bundledMass), turning * static_cast<double>(whole.bundledInertia)});

        if (!one->shock)
            for (const world::Ref<world::Pack>& child : whom.children)
                if ((one->shock = child->find("jh_ElectricShock", false))) break;
        world::Pack* by = pack()->holder();
        if (auto* shock = dynamic_cast<ElectricShock*>(one->shock.get())) return shock->goOn(by, this);
        const world::Ref<world::Pack> made = world.makeBatch(s.shock);
        if (!made) return;
        if (auto* shock = dynamic_cast<ElectricShock*>(made->find("jh_ElectricShock", false))) one->shock = shock, shock->on(whom), shock->goOn(by, this);
        made->attach(whom.root(), {});
    }

    bool ready_ = false, fires_ = false, stops_ = false, broken_ = false;  // +1c, +1d, +1f, +20
    float left_ = 0, began_ = 0;                                           // +24, +28
    std::vector<Struck> struck_;                                           // +38
    std::vector<V3> ends_;                                                 // +5c
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_LightningGun, rerun::funcs::LightningShared, rerun::funcs::LightningGun);
}
