// Leads a swarm of wisps along paths (0xc7e30), and sends it after a car that comes to its middle.
#include "funcs/car.h"
#include "funcs/flocker.h"
#include "funcs/path_controller.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::V3;

struct Shared final : SharedFunc {
    using SharedFunc::SharedFunc;
    float power = 0;                        // +34: of the chased car's engine; and which part of a path it looks at
    float near = 0, holds = 0, delay = 0;   // +38, +3c, +40
    float rests = 0, step = 0, goalNear = 0;  // +44, +48, +4c
    void load(Fields& f) override {
        f("m1_speedFactor", power), f("m1_attachRadius", near), f("m1_attachTime", holds), f("m1_attachDelay", delay), f("m1_resetTime", rests);
        f("m1_pathStep", step), f("m1_pathDistanceTolerance", goalNear);
    }
};

struct WispController final : Func {
    using Func::Func;
    bool on = false;                // +14
    float near = 0, goalNear = 0;   // +18, +1c: squares
    std::vector<Weak<Pack>> cars;   // +20
    Weak<Func> way, wisps;          // +24, +28
    Weak<Pack> chased;              // +2c
    float along = 0;                // +30: of all paths, 0 to 1
    float since = 0, freed = 0;     // +34, +38

    void drop() override { cars.clear(), Func::drop(); }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(on), h.add(near), h.add(goalNear), h.add(chased), h.add(along), h.add(since), h.add(freed);
        for (const Weak<Pack>& car : cars) h.add(car);
    }

    void packActive(bool active) override {
        if (active) world.after(0.5f, {[](World&, Object* self, int) { static_cast<WispController*>(self)->begin(); }, this, 0});
        else on = false;
    }

    void step() override {
        const Flocker* const own = swarm();
        PathController* const paths = controller();
        if (!on || !own || !paths) return;
        const Shared& s = data();
        if (chased && chased->active) {
            if (static_cast<double>(world.time()) - since > s.holds) reset();
            return;
        }
        if (chased) reset();
        for (size_t i = 0; i < cars.size(); i++) {
            if (!cars[i] || !cars[i]->active) continue;
            const V3 at = own->middle, there = cars[i]->root().place().position;
            const double x = static_cast<double>(there.x) - at.x, y = static_cast<double>(there.y) - at.y, z = static_cast<double>(there.z) - at.z;
            if (!(z * z + y * y + x * x <= near)) continue;
            world.after(s.delay, {take, this, static_cast<int>(i)});
            return;
        }
        const V3 at = worldPoint(), to = own->goal;
        const double x = static_cast<double>(to.x) - at.x, y = static_cast<double>(to.y) - at.y, z = static_cast<double>(to.z) - at.z;
        if (!(z * z + y * y + x * x <= goalNear)) return;
        const double next = static_cast<double>(s.step) + along;
        along = static_cast<float>(next > 1 ? next - 1.0 : next);
        paths->seek(along);
        lead(paths->place().position);
    }

private:
    const Shared& data() const { return static_cast<const Shared&>(*shared); }
    Flocker* swarm() const { return dynamic_cast<Flocker*>(wisps.get()); }
    PathController* controller() const { return dynamic_cast<PathController*>(way.get()); }

    template <typename F>
    void all(F each) {
        if (const Flocker* own = swarm())
            for (const Weak<Pack>& one : std::vector<Weak<Pack>>(own->swarm))
                if (one && one->active)
                    if (auto* wisp = dynamic_cast<Flocker*>(one->find("jh_Flocker", false))) each(*wisp);
    }
    void lead(const V3& to) {  // 0xc7bd0
        all([&](Flocker& wisp) { wisp.goal = to; });
    }
    void chase(Pack* car) {  // 0xc7c50
        all([&](Flocker& wisp) { wisp.chased = car; });
    }

    void begin() {  // 0xc8080
        if (packInactive) return;
        on = true;
        near = static_cast<float>(static_cast<double>(data().near) * data().near), goalNear = static_cast<float>(static_cast<double>(data().goalNear) * data().goalNear);
        wisps = pack()->find("jh_Flocker", false), way = pack()->find("jh_PathController", false);
        reset();
        for (const Ref<Pack>& one : world.active)
            if (one->kind() == 6) cars.emplace_back(one.get());
    }

    void reset() {  // 0xc7db0: to the nearest place of the paths
        chased = {};
        chase(nullptr);
        if (PathController* paths = controller()) {
            const PathController::Nearest nearest = paths->nearest(worldPoint());
            along = paths->partOfAll(nearest);
            lead(nearest.place.position);
            paths->seek(along);
        }
        freed = world.time();
    }

    static void take(World& world, Object* self, int which) {  // 0xc7cd0
        auto& own = *static_cast<WispController*>(self);
        const Shared& s = own.data();
        Pack* const car = own.cars[static_cast<size_t>(which)].get();
        if (own.packInactive || !car || !car->active) return;
        if (own.chased && own.chased->active && static_cast<double>(world.time()) - own.since <= s.holds) return;
        if (!(s.rests <= static_cast<double>(world.time()) - own.freed)) return;
        own.chased = car, own.since = world.time();
        own.chase(car);
        if (funcs::Car* its = funcs::carOf(*car)) its->takeOver(s.holds, 2, 0, s.power);
    }
};

}  // namespace

RERUN_FUNC(jh_WispController, Shared, WispController);

}  // namespace rerun::world
