// DS1's tornado (0x942c0): wanders along the paths of a pack, stays 20 seconds, is away for 30. Whatever comes into it goes round it and up.
#include <algorithm>
#include <cmath>

#include "funcs/car.h"
#include "funcs/moves.h"
#include "funcs/path.h"
#include "funcs/switches.h"
#include "physics/constraints.h"
#include "physics/soft_body.h"
#include "world/behaviours.h"
#include "world/camera.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float frequency = 0, aside = 0;  // +34, +38: it swings about its path
    float wanders = 0;               // +3c: a path of length 1 in 1/this seconds
    float circle = 0;                // +40
    float turns = 0;                 // +44: radians in a second
    float inwards = 0;               // +48
    float grip = 0;                  // +4c
    float upwards = 0;               // +50
    Ref<Object> disappears;          // +54
    Ref<Object> lines;               // +5c: the picture of the wind
    void load(Fields& f) override {
        f("wander_sin_freq", frequency), f("wander_sin_mag", aside), f("wanderRate", wanders), f("orbit_radius", circle), f("angular_velocity", turns);
        f("centrifical_ks", inwards), f("effect_kd", grip), f("upward_speed", upwards), f("m1_soundDisappear", disappears), f("speedLineSprite", lines);
    }
};

struct Tornado final : Func {
    using Func::Func;
    enum class Does : uint32_t { Away, Grows, Stays, Shrinks };
    std::string paths;          // +14: name of the pack with its paths
    Does does = Does::Away;     // +18
    float until = 0;            // +1c
    float part = 0;             // +20: of the path
    Ref<Path> path;             // +24

    void load(Fields& f) override { f("pathPackName", paths); }
    void drop() override { path = nullptr, Func::drop(); }
    void state(StateHash& h) const override { Func::state(h), h.add(static_cast<uint32_t>(does)), h.add(until), h.add(part), h.add(path ? path->id : 0u); }

    void runs(bool on) override {
        if (!on) {
            path = nullptr;
        } else if (pack()->kind() != 7) {
            seen(false);
            find();
            until = static_cast<float>(static_cast<double>(world.time()) + 48.0);
        }
    }

    physics::Answer contact(const physics::Contact& c) override {  // 0x939e0
        if (c.otherShape->byte(0x0f) & 0x10) return physics::Answer::Ignore;
        Pack& other = *c.other->pack->owner->rootPack();
        const bool car = other.kind() == 6;
        if (c.shape->byte(0x0e) == 4 && car) return physics::Answer::Stop;
        if (!world.setup.rules.overdrive() && other.kind() == 9 && other.find("dp_harpoon", false))  // PS2 0x2771a0 takes it along
            return physics::Answer::Stop;
        const Shared& s = data();
        physics::Frame& root = *other.root().body;
        const physics::Frame& own = *frame->body;
        if (car)
            if (Camera* camera = world.cameraOf(&other)) camera->goTo(camera->place.position, nullptr, false, 2);
        using Control = physics::CarControl;
        if (funcs::Car* its = funcs::carOf(other)) its->takeOver(4, 2, Control::kStiff | Control::kDisableDriving | Control::kDisableFlightStabilizer | Control::kEndsOnGround);
        V3 out{root.pose.position.x - own.pose.position.x, root.pose.position.y - own.pose.position.y, 0};
        const f32 away = physics::normalizeLength(out);
        const double turns = s.turns, circle = car ? s.circle : s.circle * 0.5;
        const V3 spin{out.x * turns, out.y * turns, f32(out.z + 1.0) * turns};
        const double pull = (static_cast<double>(s.circle) - away) * s.inwards;
        const V3 round = physics::cross(spin, V3{out.x * circle, out.y * circle, out.z * circle});
        const V3 sum = V3{out.x * pull + round.x, f32(out.y * pull) + round.y, f32(out.z * pull) + round.z} + own.speed.linear;
        world.space->drag(root, {{sum.x, sum.y, f32(s.upwards) + sum.z}, spin}, s.grip);
        return physics::Answer::Stop;
    }

    void step() override {
        if (!path) return;
        wander();
        const float size = grow();
        if (!frame->body->children.empty()) swing(world.space->softBodies().force(*frame->body->children.front()), size);
    }

    void show(Picture& picture) const override {  // 0x93d30, every picture while it acts
        if (!running || !frame || frame->body->children.empty()) return;
        const auto* texture = dynamic_cast<const Resource*>(data().lines.get());
        if (!texture) return;
        const auto& all = pack()->body->frames;
        const auto bent = std::find_if(all.begin(), all.end(), [&](const auto& one) { return one.get() == frame->body->children.front(); });
        picture.whirls.push_back({pack()->id, static_cast<uint16_t>(bent - all.begin()), &texture->data, world.time()});
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void seen(bool on) {  // 0x93790: its dust and its sound with it
        Pack& own = *pack();
        own.hidden = !on;
        own.standAside(!on);
        funcs::switchSlot(own, 12, on);
        funcs::switchSlot(own, 10, on);
    }

    void find() {  // 0x949d0
        for (const Ref<Pack>& one : world.active) {
            if (one->shared->name() != paths) continue;
            path = nullptr;
            for (const auto& func : one->funcs)
                if (auto* first = dynamic_cast<Path*>(func.get())) {
                    path = first;
                    break;
                }
            if (path) pack()->setPlace(path->from->worldPlace());
            return;
        }
    }

    void wander() {
        const Shared& s = data();
        part = static_cast<float>(world.stepLength() * static_cast<double>(s.wanders) / path->length + part);
        if (part >= 1) {
            part = 0;
            // The first other one that begins or ends there
            for (const Weak<Object>& next : path->to->pathsOut)
                if (next.get() != path.get()) {
                    path = dynamic_cast<Path*>(next.get());
                    break;
                }
        }
        const physics::AxesPlace on = path->place(part);
        const double off = physics::sine(static_cast<double>(world.time()) * s.frequency) * s.aside;
        const V3 &y = on.axes[1], at{y.x * off + on.position.x, on.position.y + f32(y.y * off), on.position.z + f32(y.z * off)};
        physics::Frame& body = *frame->body;
        physics::pushInWorld(body, {physics::springPull(at - body.pose.position, body.speed.linear, 4, 1), {}}, 4);
    }

    float grow() {
        const double now = world.time();
        const auto next = [&](Does what, double seconds) { does = what, until = static_cast<float>(now + seconds); };
        if (does == Does::Away) {
            if (now <= until) return 0;
            next(Does::Grows, 2);
            seen(true);
        } else if (does == Does::Grows) {
            const float size = static_cast<float>(1.0 - (until - now) / 2.0);
            if (size < 1) return size;
            next(Does::Stays, 20);
            return 1;
        } else if (does == Does::Stays) {
            if (until < now) {
                next(Does::Shrinks, 2);
                if (const auto* sound = dynamic_cast<const Resource*>(data().disappears.get())) world.hear(*this, {&sound->data, worldPoint(), {}});
            }
            return 1;
        } else {
            const float size = static_cast<float>((until - now) / 2.0);
            if (size > 0) return size;
            next(Does::Away, 30);
            seen(false);
        }
        return 0;
    }

    // Its body: the middle goes round, both ends turn about the way to it
    void swing(physics::SoftBody& soft, float size) const {
        const f32 far = physics::sine(static_cast<double>(world.time()) * 3.0) * 12.0, angle = static_cast<double>(world.time()) * 0.125;
        const std::array<V3, 3> goes{V3{}, V3{0, physics::sine(static_cast<double>(angle)) * far, physics::cosine(static_cast<double>(angle)) * far}, V3{}};
        if (soft.priority < 5) soft.priority = 4, soft.setSpring(12, 1);
        const std::vector<V3>& rest = soft.shape->rest.at;
        physics::SoftPoints by{{0, physics::SoftForm::Curved}, std::vector<V3>(7)};
        by.at[3] = goes[1];
        const V3 middle = goes[1] + rest.at(3);
        const f32 turn = static_cast<double>(world.time()) * data().turns;
        for (size_t end = 0; end < 2; end++) {
            const V3 *at = &rest.at(4 * end), &goesEnd = goes[2 * end];
            const double x = at[1].x + at[0].x, y = at[1].y + at[0].y;
            const f32 z = at[1].z + at[0].z;
            const V3 up{at[2].x - f32(x * 0.5), at[2].y - f32(y * 0.5), at[2].z - z * 0.5};
            const V3 centre{f32(x * 0.25) + at[2].x * 0.5, y * 0.25 + at[2].y * 0.5, f32(z * 0.25) + f32(at[2].z * 0.5)};
            const V3 there = centre + goesEnd;
            V3 way{centre.x + goesEnd.x - middle.x, centre.y + goesEnd.y - middle.y, there.z - middle.z};
            if (end == 0) way = -way;
            physics::Q4 turned = physics::bringXY(way, up);
            physics::turnAbout(turned, 0, static_cast<double>(turn));
            for (size_t i = 0; i < 3; i++) {
                const V3 to = physics::rotate(turned, at[i] - centre);
                by.at[4 * end + i] = {f32(to.x * static_cast<double>(size) - at[i].x) + there.x, f32(to.y * static_cast<double>(size) - at[i].y) + there.y,
                                      f32(to.z * static_cast<double>(size)) - at[i].z + there.z};
            }
        }
        soft.push(by, f32(soft.spring.way / (world.space->softBodies().time.rate - soft.spring.speed)));
    }
};

}  // namespace

RERUN_FUNC(dp_tornado, Shared, Tornado);

}  // namespace rerun::world
