// A thorn: cars that touch it lose their air (dp_thornHandler). Those of crystal shatter, the others move about.
#include <array>

#include "funcs/arena.h"
#include "funcs/car.h"
#include "funcs/chance.h"
#include "funcs/kill_commentary.h"
#include "funcs/match_parts.h"
#include "funcs/moves.h"
#include "funcs/thorns.h"
#include "physics/soft_body.h"
#include "physics/stunt.h"
#include "funcs/wound.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    std::array<Ref<Object>, 3> punctures;  // +34, +3c, +44
    Ref<Object> shatters, grows;           // +54, +5c
    bool crystal = false;                  // +64
    std::array<std::string, 5> shards;     // +6c
    std::array<float, 3> times{};          // +94: of the three movements
    float slower = 0;                      // +a0
    void load(Fields& f) override {
        Ref<Object> deflating;             // +4c
        float delay = 0;                   // +68: nothing reads these two
        f("m1_SoundPunctureA", punctures[0]), f("m1_SoundPunctureB", punctures[1]), f("m1_SoundPunctureC", punctures[2]);
        f("m1_SoundDeflating", deflating), f("m1_SoundShatter", shatters), f("m1_SoundReGrow", grows), f("m1_DoShatter", crystal), f("m1_ReGrowMinDelay", delay);
        f("m1_ShatterShard1", shards[0]), f("m1_ShatterShard2", shards[1]), f("m1_ShatterShard3", shards[2]), f("m1_ShatterShard4", shards[3]), f("m1_ShatterShard5", shards[4]);
        f("m1_totalAnimTime0", times[0]), f("m1_totalAnimTime1", times[1]), f("m1_totalAnimTime2", times[2]), f("m1_AnimSpeedScale", slower);
    }
};

class Thorn final : public Func {
public:
    using Func::Func;

    void loaded() override {  // 0x874a0
        funcs::setKillLines(*pack(), {267});
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0x88670
        if (message.kind == MessageKind::Spawned) {
            world.after(0, {[](World&, Object* self, int) { static_cast<Thorn*>(self)->begin(); }, this, 0});
            if (data().crystal) play(data().grows, worldPoint());
        } else if (message.kind == MessageKind::Damage && data().crystal) {
            // Later a crystal goes to pieces by anything that hurts it, however little (PS2 0x274310, HD 0x538b4)
            const int state = static_cast<const Damage&>(message).newState;
            if (world.setup.rules.overdrive() ? state != 0 : state == 5) shatter();
        }
        Func::receive(message, delivery);
    }
    physics::Answer contact(const physics::Contact& c) override {
        if (!on_ || c.otherShape->byte(0x0f) & 0x10) return physics::Answer::Go;
        const Delivery there = deliveryOf(c);
        Pack& other = *there.from->pack;
        Pack& root = *other.rootPack();
        if (world.setup.rules.overdrive()) {  // HD 0x538b4, PS2 0x274310
            if (!root.driven || (c.otherShape->byte(0x0f) & 1)) return physics::Answer::Go;
            V3 way = (c.other->pose.position - worldPoint()) * 0.25 - c.normal;
            way.z = 0;
            physics::normalize(way);
            if (auto* car = funcs::carOf(root)) car->throwOver(way, 0.875, 0.5, true);
            Pack* source = data().crystal ? pack() : handler_ ? handler_->pack() : nullptr;
            Func* cause = source ? source->find("dwKillCommentary", false) : nullptr;
            funcs::slash(root, {0x1.999998p-2, 10, nullptr, cause}, c.middle, way);
            if (data().crystal && pack()->shallBeActive) pack()->rootPack()->setDamage(5);
            return physics::Answer::Stop;
        }
        if (!handler_) return physics::Answer::Go;
        const Punctured* flies = root.notes.find<Punctured>();
        const bool already = flies && flies->on;
        if (other.kind() == 9 || already) {
            if (data().crystal) shatter();
            return already ? physics::Answer::Stop : physics::Answer::Go;
        }
        if (root.shared->toyed) {
            if (handler_->has(root)) return Func::contact(c);
            puncture(root, there.place.position);
            return physics::Answer::Stop;
        }
        if (root.shared->brittle) root.hurt(root.root(), 1, pack()->rootPack(), nullptr, there.place.position, c.normal);
        return physics::Answer::Go;
    }

    void step() override {  // 0x875e0, 0x87580
        if (data().crystal) return;
        const double time = 1.0 / data().slower * world.stepLength() + time_;
        time_ = static_cast<float>(time);
        if (time >= whole_) {
            time_ = 0;
            if (++rounds_ > most_) next();
        }
        pack()->rootPack()->setSignal(1, time_);
    }

    void drop() override { handler_ = nullptr, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on_), h.add(time_), h.add(whole_), h.add(movement_), h.add(rounds_), h.add(most_);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    void play(const Ref<Object>& sound, const V3& at) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, at, {}});
    }

    void begin() {  // 0x87ac0
        if (on_) return;
        handler_ = dynamic_cast<ThornHandler*>(findInWorld(world, "dp_thornHandler"));
        // PS2 0x273870 arms every thorn. In Boss Bash there is no
        // puncture handler. Only the optional commentary needs it.
        if (!handler_ && !world.setup.rules.overdrive()) return;
        on_ = true;
        if (data().crystal) return;
        const float wait = static_cast<float>(world.random.next() * static_cast<double>(1.52592554e-06f));
        world.after(wait, {[](World&, Object* self, int) { static_cast<Thorn*>(self)->next(); }, this, 0});
    }

    void puncture(Pack& root, const V3& at) {
        root.notes.get<Punctured>().on = true;
        const V3 own = worldPoint();
        V3 way{at.x - own.x, at.y - own.y, 0};
        physics::normalize(way);
        ThornHandler::Balloon balloon;
        balloon.pack = &root;
        balloon.hole = physics::rotateBack(root.root().place().turn, way * -1.0);
        const double away = handler_->away();
        balloon.about = {way.x * away + at.x, way.y * away + at.y, f32(way.z * away) + at.z};
        if (const Camera* camera = world.cameraOf(&root)) balloon.seenAlong = physics::axisX(camera->place.turn);
        // 0x87720: over the ground there, if there is any
        const V3 down = -world.up();
        physics::Ray ray;
        for (int i = 0; i < 3; i++) ray.from[i] = balloon.about[i] - (static_cast<double>(down[i]) + down[i]);
        ray.along = down;
        ray.length = 14;
        ray.onlyFixed = true;
        ray.meets = {false, false, false, true};
        physics::RayHit hit;
        if (world.space->ray(ray, hit)) balloon.about = hit.point;
        world.space->softBodies().bendAsOne(*root.root().body);
        handler_->add(balloon);
        root.notes.get<DriverCues>().bits |= DriverCues::kHelpless;
        if (funcs::Car* car = funcs::carOf(root)) car->takeOver(handler_->seconds(), 2, 0xf);
        const uint32_t which = world.random.below(3);  // 0x87430
        play(data().punctures[2 - which], at);
    }

    void next() {  // 0x87390
        if (packInactive) return;
        const uint32_t to = world.random.below(3);
        whole_ = data().times[to];
        // 0x87280: functions of the pack move it
        Pack& own = *pack()->rootPack();
        constexpr uint8_t kFirst = 0xf;
        for (uint32_t i = 0; i < 3; i++)
            if (i != to) switchSlot(own, static_cast<uint8_t>(kFirst + i), false);
            else if (movement_ != to) switchSlot(own, static_cast<uint8_t>(kFirst + i), true);
        movement_ = to;
        rounds_ = 0;
        time_ = 0;
        most_ = static_cast<int32_t>(world.random.next() & 3);
    }

    // PS2 0x273960 picks one batch for the whole spray, which is only to be looked at
    void scatter() {
        on_ = false;
        const Shared& s = data();
        play(s.shatters, worldPoint());
        const pita::Pack* mesh = world.meshOf(s.shards[world.random.below(5)]);
        if (!mesh) return;
        const auto middle = worldPlace();
        const auto box = funcs::boxAtRest(*pack());
        for (int i = 0; i < 12; ++i) {
            const V3 offset{funcs::aside(world.random) * box.half.x * 0.25, funcs::aside(world.random) * box.half.y * 0.25,
                            funcs::part(world.random) * box.half.z};
            V3 way = physics::rotate(middle.turn, offset);
            const physics::Pose from{middle.position + way, middle.turn};
            physics::normalize(way);
            world.bursts.debris(world, *mesh, from, {way * 12.0, physics::cross(way * 2.0, V3{0, 0, 1})}, 1.5);
        }
    }

    void shatter() {  // 0x88000
        if (!on_) return;
        const Shared& s = data();
        Pack& own = *pack()->rootPack();
        if (world.setup.rules.overdrive()) scatter();
        if (own.shallBeActive) own.setDamage(5);
        if (world.setup.rules.overdrive()) return;
        play(s.shatters, worldPoint());
        const physics::Pose middle = worldPlace();
        const physics::Box box = funcs::boxAtRest(*pack());
        for (int i = 0; i < 24; i++) {
            const Ref<Pack> shard = world.makeBatch(s.shards[world.random.below(5)]);
            if (!shard) continue;
            physics::Pose place = middle;
            const V3 axes[3] = {physics::axisX(middle.turn), physics::axisY(middle.turn), physics::axisZ(middle.turn)};
            for (int k = 0; k < 3; k++) {
                const f32 size = static_cast<double>(box.half[k]) + box.centre[k];
                const f32 part = funcs::aside(world.random);
                place.position.x = f32(part * axes[k].x * size) * 0.5 + place.position.x;
                place.position.y = f32(part * axes[k].y * size * 0.5) + place.position.y;
                place.position.z = f32(part * axes[k].z) * size * 0.5 + place.position.z;
            }
            V3 way = place.position - middle.position;
            physics::normalize(way);
            way = way * 5.0;
            shard->setSpeed({way, physics::cross(way, V3{0, 0, 1})});
            shard->setPlace(place);
            shard->activate();
        }
    }

    bool on_ = false;             // +14
    float time_ = 0, whole_ = 2;  // +18, +1c
    uint32_t movement_ = 0;       // +20
    int32_t rounds_ = 0, most_ = 0;  // +24, +28
    Weak<ThornHandler> handler_;  // +2c
};

}  // namespace

RERUN_FUNC(dp_thorn, Shared, Thorn);

}  // namespace rerun::world
