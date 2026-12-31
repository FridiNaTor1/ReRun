// JG1's rope bridge (0xce920 to 0xcf830): every plank slides up and down on a spring of its own and turns towards its neighbours. What a plank carries pulls
// at all of them, less from plank to plank and least at the ends.
#include <algorithm>
#include <cmath>
#include <numbers>

#include "funcs/arena.h"
#include "physics/joints.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/match_bridge.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::MovingJoint;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t sensor = 0;               // +34: below 0 any shape
    float weighs = 0;                 // +38: what one contact in a step weighs, whatever it is that touches
    float pull = 0, less = 0;         // +3c, +40: less from plank to plank
    float stiffness = 0, damping = 0;  // +48, +4c
    void load(Fields& f) override {
        float most = 0;               // +44: nothing reads it
        f("m1_sensorId", sensor), f("m1_carMass", weighs), f("m1_pushForce", pull), f("m1_forceDecayRate", less), f("m1_maxDisplacement", most);
        f("m1_reboundKs", stiffness), f("m1_reboundKd", damping);
    }
};

struct RopeBridge final : Func {
    using Func::Func;
    struct Plank {  // 0x14 bytes, in the list at +18
        MovingJoint *slides, *turns;
        float lightness, load = 0, force = 0;
        double sine = 0;  // of its place, 0 at the ends and most in the middle
    };
    bool here = false;          // +14
    std::vector<Plank> planks;
    float apart = 0;            // +1c: from the first to the second

    void state(StateHash& h) const override {
        Func::state(h);
        h.add(here);
        for (const Plank& plank : planks) h.add(plank.load), h.add(plank.force);
    }

    void packActive(bool active) override {
        here = active;
        planks.clear();
        if (!active) return;  // 0xcf3a0
        for (const physics::Frame* child : frame->body->children)  // 0xcf660
            planks.push_back({&physics::jointOf(*child), &physics::jointOf(*child->children.front()), static_cast<float>(1.0 / child->body->mass)});
        const int count = static_cast<int>(planks.size());
        const float half = static_cast<float>(count * 0.5), part = static_cast<float>(1.0 / count * 2);
        for (int k = 0; k < count; k++)
            planks[static_cast<size_t>(k)].sine = physics::sine((1.0 - std::abs(k - static_cast<double>(half)) * part) * (std::numbers::pi_v<float> / 2));
        const auto& c = frame->body->children;
        apart = static_cast<float>(std::abs(static_cast<double>(c[0]->body->rest.position.x) - c[1]->body->rest.position.x));
    }

    physics::Answer contact(const physics::Contact& c) override {
        if (!funcs::sensorHears(data().sensor, c)) return physics::Answer::Go;
        for (Plank& plank : planks)  // 0xcede0
            if (plank.turns == c.frame->joint.get()) {
                plank.load = static_cast<float>(static_cast<double>(data().weighs) + plank.load);
                break;
            }
        return Func::contact(c);
    }

    void step() override {
        if (!here) return;
        spread();
        move();
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }

    void spread() {  // 0xcee20
        const Shared& s = data();
        const int count = static_cast<int>(planks.size());
        for (int i = 0; i < count; i++) {
            Plank& loaded = planks[static_cast<size_t>(i)];
            loaded.load = static_cast<float>(static_cast<double>(frame->body->children[static_cast<size_t>(i)]->body->mass) + loaded.load);
            if (loaded.load <= 0) continue;
            for (int k = 0; k < count; k++) {
                const float left = std::clamp(static_cast<float>(1.0 - std::abs(k - i) * static_cast<double>(s.less)), 0.0f, 1.0f);
                Plank& pulled = planks[static_cast<size_t>(k)];
                pulled.force = static_cast<float>(-(pulled.sine * s.pull * loaded.load * left) + pulled.force);
            }
        }
    }

    void move() {  // 0xcef70
        const Shared& s = data();
        // The original's third plank and all after it turn as the one before them should, the second one as if the next one stood as high as itself
        const MovingJoint *before = nullptr, *own = planks[0].slides, *next = planks[1].slides;
        const auto slope = [&](const MovingJoint& from, const MovingJoint& to) {
            return physics::arcTangent(static_cast<double>(from.angles()[0]) - to.angles()[0], apart);
        };
        for (size_t i = 0; i < planks.size(); i++) {
            Plank& plank = planks[i];
            const double way = plank.slides->angles()[0], speed = plank.slides->speeds()[0];
            const float spring = static_cast<float>(plank.force - way * s.stiffness);
            const f32 push = (spring - speed * s.damping) * plank.lightness;
            plank.slides->push(&push, 5);
            plank.load = plank.force = 0;
            const float turn = static_cast<float>(before ? (slope(*own, *next) + slope(*before, *own)) * 0.5 : slope(*own, *next));
            before = own, own = next;
            if (i + 1 < planks.size()) next = planks[i + 1].slides;
            physics::Motion to;
            to.angular.z = turn;
            plank.turns->setWay(to);
        }
    }
};

}  // namespace

// dwJG1RopeBridge0 on the original disc, on frame 1. The later
// bridge lacks the spring driver and has a single curved pose instead.
void addRopeBridge(Pack& pack) {
    Ref<Shared> settings = new Shared(pack.world);
    settings->made = findFuncClass("jh_RopeBridge");
    settings->frame = 1;
    settings->stepList = 1;
    settings->contactOrder = 1;
    settings->sensor = 1;
    settings->weighs = 712;
    settings->pull = 5;
    settings->less = 0.05f;
    settings->stiffness = 4000;
    settings->damping = 100;
    Ref<RopeBridge> driver = new RopeBridge(pack.world);
    driver->shared = settings;
    driver->frame = pack.frames.at(1).get();
    pack.funcs.push_back(driver);
}

RERUN_FUNC(jh_RopeBridge, Shared, RopeBridge);

}  // namespace rerun::world
