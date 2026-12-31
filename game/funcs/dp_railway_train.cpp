// The train over dw_DS2's bridge: an engine, two box cars and a caboose, which come from time to time and go along the paths of its pack.
#include <algorithm>
#include <cmath>

#include "funcs/car.h"
#include "funcs/path.h"
#include "physics/joints.h"
#include "physics/soft_body.h"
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
    std::string engine, boxCar, caboose;  // +34, +3c, +44
    float delay = 0;                      // +4c
    float speed = 0;                      // +50: along the paths, in a second
    Ref<Object> starts, hits;             // +54, +64
    void load(Fields& f) override {
        Ref<Object> chunkify;  // +5c: nothing plays it
        f("m1_engine", engine), f("m1_boxCar", boxCar), f("m1_cabooseCar", caboose);
        f("m1_delayTime", delay), f("m1_pathStep", speed);
        f("m1_soundTrainStart", starts), f("m1_soundChunkify", chunkify), f("m1_soundHit", hits);
    }
};

class Train final : public Func {
public:
    using Func::Func;

    void runs(bool on) override {  // 0x95460
        if (on) {
            const Shared& s = data();
            for (const std::string& batch : {s.engine, s.boxCar, s.boxCar, s.caboose})
                if (const Ref<Pack> car = world.makeBatch(batch)) cars_.push_back(car);
            stop();
        } else {
            hear(nullptr);
            cars_.clear();
        }
    }
    void receive(const Message& message, const Delivery& delivery) override {  // 0x95260
        if (message.kind == MessageKind::SetSwitch && static_cast<const SetSwitch&>(message).value == 1 && flags() && !running_) start();
        Func::receive(message, delivery);
    }
    // Of the engine, too
    physics::Answer contact(const physics::Contact& c) override {
        if (c.shape->byte(0x0e) != 4 || c.otherShape->byte(0x0f) & 0x11) return physics::Answer::Go;
        const Delivery there = deliveryOf(c);
        Pack& other = *there.from->pack->rootPack();
        if (world.setup.rules.overdrive()) {  // HD 0x49e84, PS2 0x26f700. One blow per pass.
            // HD 0x49b18-0x49c30. Every contact holds the camera, even on a car already hit.
            if (Camera* camera = world.cameraOf(&other)) {
                V3 away = camera->place.position - c.point;
                if (away.z < 0) away.z = 0;
                const f32 y2 = away.y * away.y;
                const f32 xy2 = away.x * away.x + y2;
                const float distance2 = f32(away.z * away.z + xy2).value();
                if (distance2 <= 64) {  // 0x49a24, 0x49a28. Normalize as at 0x1a4248.
                    away = distance2 > 0 ? away * static_cast<double>(1.0f / std::sqrt(distance2)) : V3{0, 0, 1};
                    camera->speed = away * 128;
                }
                camera->standStill(2);
            }
            if (std::none_of(struck_.begin(), struck_.end(), [&](const auto& p) { return p.get() == &other; })) {
                struck_.emplace_back(&other);
                Func* cause = pack()->find("dwKillCommentary", false);
                funcs::impact(other, {0x1.999998p-1, 5, nullptr, cause, false, false, physics::Pose{c.otherPoint, physics::bringZ(c.normal)}}, -c.normal, 1, 0);
            }
            return Func::contact(c);  // the train goes on pushing: neither version writes an answer here (PS2 contact +1e)
        }
        if (funcs::shielded(other)) return physics::Answer::Stop;
        if (other.kind() == 6) {
            if (auto* custom = dynamic_cast<funcs::CustomCar*>(other.find("dp_CustomCar", false))) custom->crushed();
            if (Camera* camera = world.cameraOf(&other)) camera->speed.z = 160, camera->standStill(2);
            other.setDamage(5, nullptr, pack()->find("dwKillCommentary", false), 5);
            world.shakePad(&other, 0.75f, 0.875f, 0.25f, 8);
            return physics::Answer::Stop;
        }
        if (!other.shared->brittle) return Func::contact(c);
        play(data().hits, other.root().place().position);
        other.hurt(other.root(), 1, nullptr, nullptr, there.place.position, c.normal);
        return physics::Answer::Stop;
    }

    void step() override {  // 0x95240
        if (running_ && !go()) stop();
    }

    void drop() override { cars_.clear(), heard_ = nullptr, Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(running_), h.add(backwards_), h.add(at_);
        for (const Ref<Pack>& car : cars_) h.add(car);
        if (world.setup.rules.overdrive())
            for (const auto& target : struck_) h.add(target);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    bool flags() const { return world.setup.mode == pita::GameMode::Flags; }
    float speed() const { return backwards_ ? -data().speed : data().speed; }
    void play(const Ref<Object>& sound, const V3& at) {
        if (const auto* one = dynamic_cast<const Resource*>(sound.get())) world.hear(*this, {&one->data, at, {}});
    }
    void hear(Pack* engine) {
        if (heard_) listenTo(*heard_, false);
        heard_ = engine;
        if (heard_) listenTo(*heard_, true);
    }

    // The next car's place: `least` to 128 is what a car goes in one second
    float behind(float at, const Pack& car, const V3& way, double least, float speed) const {
        const double length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
        const f32 half = world.space->softBodies().shape(*car.root().body)->half.x;  // l1_frame +9c
        return static_cast<float>(at - (half + half) / std::clamp(length, least, 128.0) * speed);
    }

    void stop() {  // 0x95070
        struck_.clear();
        running_ = false;
        hear(nullptr);
        for (const Ref<Pack>& car : cars_) car->deactivate();
        if (!flags()) world.after(data().delay, {[](World&, Object* self, int) { static_cast<Train*>(self)->start(); }, this, 0});
    }

    void start() {  // 0x94e20
        if (cars_.empty()) return;
        running_ = true;
        if (flags()) at_ = 0, backwards_ = false;
        else backwards_ = !backwards_;
        hear(cars_.front().get());
        float at = at_;
        for (const Ref<Pack>& car : cars_) {
            V3 place, way;
            placeOnWay(*pack(), at, place, way);
            way = way * static_cast<double>(speed());
            car->setPlace({place, physics::along(way)});
            car->setSpeed({way, {}});
            car->activate();
            at = behind(at, *car, way, 4, speed());
        }
        play(data().starts, pack()->root().place().position);
    }

    // 0x95100: false when the engine is at the end
    bool go() {
        const float before = at_;
        at_ = static_cast<float>(static_cast<double>(world.stepLength()) * speed() + at_);
        float at = at_;
        bool on = true;
        for (const Ref<Pack>& car : cars_) {  // 0x94c60
            physics::Frame& root = *car->root().body;
            V3 place, way;
            const bool there = placeOnWay(*pack(), at, place, way);
            if (car == cars_.front() && !there) on = false, at_ = before;
            way = way * static_cast<double>(speed());
            const V3 turn = physics::axisAngle(physics::turnOver(root.pose.turn, physics::along(way)));
            physics::pushInWorld(root, {physics::springPull(place - root.pose.position, root.speed.linear - way, 4, 1),
                                        physics::springPull(turn, root.speed.angular, 4, 1)}, 4);
            at = behind(at, *car, way, 8, speed());
        }
        return on;
    }

    bool running_ = false;         // +14
    bool backwards_ = true;        // +15: turned round before each start
    std::vector<Ref<Pack>> cars_;  // +18
    float at_ = 0;                 // +1c: where the engine is
    std::vector<Weak<Pack>> struck_;
    Ref<Pack> heard_;              // +20
};

}  // namespace

RERUN_FUNC(dp_railway_train, Shared, Train);

}  // namespace rerun::world
