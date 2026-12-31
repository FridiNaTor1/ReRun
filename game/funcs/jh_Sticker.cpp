// Stays where it hits when it comes with its point ahead and fast enough: the dynamite of the crossbow
#include <algorithm>
#include <cmath>

#include "funcs/arena.h"
#include "funcs/bullet_hole.h"
#include "funcs/car.h"
#include "funcs/explosion.h"
#include "funcs/points.h"
#include "funcs/throw.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/fields.h"

namespace rerun::funcs {
namespace {

struct StickerShared final : world::SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t score = 0;                                   // +34
    int32_t sensor = 0;                                  // +38
    float slowest = 0, widest = 0;                       // +3c, +40: degrees between its x and the way to where it touches
    bool everywhere = false, cars = false, solid = false;  // +44, +45, +46: to anything; to a car and what hangs on it; to what never moves
    bool unread = false;                                 // +47: m1_traceToMesh
    world::MessageList stuck;                            // +48
    void load(world::Fields& f) override {
        f("m1_stickScoreId", score), f("m1_collisionSensorId", sensor), f("m1_minSpeed", slowest), f("m1_maxAngle", widest);
        f("m1_stickToAnything", everywhere), f("m1_stickToCars", cars), f("m1_stickToWorld", solid), f("m1_traceToMesh", unread), f("m1_stickMsgs", stuck);
    }
};

class Sticker final : public world::Func {
public:
    using Func::Func;

    void load(world::Fields& f) override { f("m0_stickMsgs", messages_); }
    void drop() override {
        messages_.clear();
        Func::drop();
    }
    void state(world::StateHash& h) const override { Func::state(h), h.add(stuck_), h.add(owner_); }

    void receive(const world::Message& message, const world::Delivery& delivery) override {  // 0xf43a0
        if (message.kind == world::MessageKind::Spawned) {
            stuck_ = false;
            owner_ = delivery.from ? delivery.from->pack->rootPack() : nullptr;
        }
        Func::receive(message, delivery);
    }

    physics::Answer contact(const physics::Contact& c) override {
        const Shared& s = data();
        if (stuck_ || !sensorHears(s.sensor, c)) return physics::Answer::Go;
        const world::Delivery there = deliveryOf(c);
        world::Pack& hit = *there.from->pack;
        if (!s.everywhere && !(s.cars && hit.rootPack()->kind() == 6) && !(s.solid && hit.body->contactClass == 3)) return physics::Answer::Go;
        const physics::V3 &other = there.from->speed().linear, own = worldSpeed().linear;
        const double x = static_cast<double>(other.x) - own.x, y = static_cast<double>(other.y) - own.y;
        const physics::f32 z = static_cast<double>(other.z) - own.z;
        if (std::sqrt(x * x + y * y + z * z) < s.slowest) return physics::Answer::Go;
        // PS2 0x2cb690. Test the angle of the shaft against the surface, with a steeper limit on the ground.
        if (world.setup.rules.overdrive()) {
            if ((hit.kind() == 8 && hit.driven) || shielded(hit)) return physics::Answer::Go;
            const double limit = c.normal.z > 0.75 ? -0.75 : -0.125;
            if (dot(axisX(frame->place().turn), c.normal) >= limit) return physics::Answer::Go;
            pin(*there.from, c.middle, -c.normal);
            return physics::Answer::Stop;
        }
        const physics::V3 ahead = axisX(worldPlace().turn);
        physics::V3 way = there.place.position - worldPoint();
        normalize(way);
        const double cosine = std::clamp(physics::f32(way.z * ahead.z + way.y * ahead.y + way.x * ahead.x).value(), -1.0f, 1.0f);
        const double angle = physics::arcTangent(std::sqrt((1.0 - cosine) * (1.0 + cosine)), cosine);
        if (s.widest < angle * static_cast<double>(57.29578f)) return physics::Answer::Go;
        stick(*there.from, there.place);
        return physics::Answer::Go;
    }

private:
    using Shared = StickerShared;
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void pin(world::Frame& hit, const physics::V3& point, const physics::V3& into) {  // PS2 0x2cb370, HD 0x12087c
        if (hit.pack->kind() == 6 && data().score == 12) {
            // The stick and the later blast both belong to the launcher (slot 10).
            const auto* blast = dynamic_cast<Exploder*>(pack()->find("jh_Exploder", false));
            wound(*hit.pack, {0, 2, owner_.get(), blast ? blast->weapon.get() : nullptr, true});
        }
        stuck_ = true;
        world::Pack& own = *pack();
        const auto centre = point - into * (boxOf(*frame).half.x * 0.25);
        const auto& at = hit.place();
        own.attach(hit, {pointBack(at, centre), physics::along(physics::rotateBack(at.turn, into))});
        world.send(static_cast<Shared&>(*shared).stuck, this, frame.get(), nullptr);
        world.send(messages_, this, frame.get(), nullptr);
    }

    void stick(world::Frame& hit, const physics::Pose& touch) {  // 0xf41b0
        if (const int points = pointsFor(data().score); hit.pack->kind() == 6 && points > 0) {
            hit.pack->setDamage(1, owner_.get(), nullptr, points);
            hit.pack->setDamage(0, owner_.get());
        }
        world::Pack& own = *pack();
        stuck_ = true;
        auto* finder = dynamic_cast<BulletHole*>(own.find("dp_BulletHole", false));
        if (auto hole = finder ? finder->holeAt(hit, touch.position, worldSpeed().linear) : std::nullopt) {
            const auto over = [](physics::Pose& pose) { turnAbout(pose.turn, 2, static_cast<double>(3.1415927f)); };  // its point looks in
            physics::Pose place = multiply(hole->frame->place(), hole->at);
            over(place), over(hole->at);
            own.setPlace(place);
            own.attachLater(*hole->frame, hole->at);
        } else {
            const physics::Pose& at = hit.place();
            const physics::Pose in{pointBack(at, touch.position), turnFromTo(at.turn, own.root().place().turn)};  // 0x1dc4d0
            holdStill(own);
            own.attachLater(hit, in);
        }
        world.send(static_cast<Shared&>(*shared).stuck, this, frame.get(), nullptr);
        world.send(messages_, this, frame.get(), nullptr);
    }

    world::MessageList messages_;     // +14
    bool stuck_ = false;              // +1c
    world::Weak<world::Pack> owner_;  // +20
};

}  // namespace
}  // namespace rerun::funcs

namespace rerun::world {
RERUN_FUNC(jh_Sticker, rerun::funcs::StickerShared, rerun::funcs::Sticker);
}
