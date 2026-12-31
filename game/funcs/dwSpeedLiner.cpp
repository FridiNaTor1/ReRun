// Lines in the air behind what swings or flies: points of its pack leave a curve over the last three steps while they move
// ahead of their surface. How long they do and rest takes the game's random numbers under the original rules, so the points move in the step.
// Every car has 32 of them.
#include "funcs/speed_liner.h"

#include <vector>

#include "physics/soft_body.h"
#include "pita/pack.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;
using physics::V3;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
    int32_t count = 0;              // +34
    bool applyToChildren = false;   // +38: only where the original's own tools chose the points
    void load(Fields& f) override {
        f("emiterCount", count);
        f("applyToChildren", applyToChildren);
    }
};

struct SpeedLiner final : funcs::SpeedLines {
    using SpeedLines::SpeedLines;

    // 0x44 bytes each, +14
    struct Point {
        V3 at, out;               // +0, +c: in its frame; `out` is 1/16 away from the surface
        uint8_t frame = 0;        // +18: of the pack's own
        std::array<V3, 3> way;    // +1c, +28, +34: in the world, now and the two steps before
        bool drawing = false;     // +40
        uint8_t steps = 0;        // +41: until it stops or may start again
    };
    std::vector<Point> points;

    void load(Fields& f) override {
        for (const pita::SpeedLine& line : f.speedLines()) {
            Point& p = points.emplace_back();
            p.at = line.from, p.out = line.to, p.frame = line.frame;
        }
    }

    const Frame& frameOf(const Point& p) const { return *pack()->frames.at(p.frame); }
    V3 inWorld(const Point& p, const V3& v) const { return physics::softPoint(*pack()->body->frames.at(p.frame), v); }  // on a bent frame it bends with it

    // 0x59900 with command 0x61
    void runs(bool on) override {
        if (!on) return;
        const double step = world.stepLength();
        for (Point& p : points) {
            const V3 now = inWorld(p, p.at);
            const Frame& of = frameOf(p);
            const V3 speed = physics::cross(of.speed().angular, now - of.place().position) + of.speed().linear;
            if (speed.x * speed.x + speed.y * speed.y + speed.z * speed.z > 16.0) {
                const double x = speed.x * step, y = speed.y * step;
                const f32 z = speed.z * step;
                const double x1 = now.x - x, y1 = now.y - y;
                p.way[0] = {x1, y1, now.z - z};
                const double y2 = y1 - y;
                p.way[1] = {x1 - x, y2, p.way[0].z - z};
                p.way[2] = {p.way[1].x - x, y2 - y, p.way[1].z - z};
                p.drawing = true;
            } else {
                p.way.fill(now);
                p.drawing = false;
            }
            p.steps = 8;
        }
    }

    void rest(float seconds) override {
        uint8_t steps = static_cast<uint8_t>(physics::toNearest(static_cast<double>(seconds) * World::kStepsPerSecond));
        for (Point& p : points) p.drawing = false, p.steps = steps++;
    }

    // The lines are for the eye only. The later editions' cars have none, so under Overdrive they leave the game's numbers alone
    Random& random() const { return world.setup.rules.overdrive() ? world.bursts.dice() : world.random; }

    // 0x58f20
    void step() override {
        const double step = world.stepLength();
        const f32 least = step * step * (step * step) * 9216.0;  // the square of 96 step²
        for (Point& p : points) {
            p.way[2] = p.way[1];
            p.way[1] = p.way[0];
            p.way[0] = inWorld(p, p.at);
            if (p.drawing) {
                if (--p.steps == 0) {
                    p.drawing = false;
                    p.steps = static_cast<uint8_t>((random().next() & 15) + 2);
                }
            } else if (p.steps) {
                p.steps--;
            } else if (starts(p, least)) {
                p.drawing = true;
                p.steps = 8;
            } else {
                p.steps = static_cast<uint8_t>((random().next() & 3) + 4);
            }
        }
    }

    // Its way is bent enough, it slows down, and it moves away from its surface
    bool starts(const Point& p, double least) const {
        // 0x58aa0: way(t) = way[0] + b t + a t², through way[1] at a half and way[2] at 1
        const V3 &p0 = p.way[0], &p1 = p.way[1], &p2 = p.way[2];
        const double x1 = p1.x - p0.x, y1 = p1.y - p0.y, x2 = p2.x - p0.x;
        const f32 z1 = p1.z - p0.z, y2 = p2.y - p0.y, z2 = p2.z - p0.z;
        const V3 b(x1 * 4.0 - x2, y1 * 4.0 - y2, z1 * 4.0 - z2);
        const V3 a(x2 + x2 - x1 * 4.0, y2 + y2 - y1 * 4.0, z2 + z2 - z1 * 4.0);
        if (!(a.x * a.x + a.y * a.y + a.z * a.z > least)) return false;
        if (!(b.z * a.z + b.y * a.y + b.x * a.x < 0)) return false;
        const V3 out = inWorld(p, p.out);
        const double x = out.x - p0.x, y = out.y - p0.y, z = out.z - p0.z;
        return b.z * z + b.y * y + b.x * x >= 0;
    }

    void show(Picture& picture) const override {
        for (const Point& p : points)
            if (p.drawing) picture.speedLines.push_back({pack()->id, static_cast<uint32_t>(&p - points.data()), inWorld(p, p.at), p.way, inWorld(p, p.out), p.steps});
    }

    void state(StateHash& h) const override {
        Func::state(h);
        if (world.setup.rules.overdrive()) return;
        for (const Point& p : points) {
            for (const V3& v : p.way) h.add(v);
            h.add(p.drawing);
            h.add(p.steps);
        }
    }
};

}  // namespace

RERUN_FUNC(dwSpeedLiner, Shared, SpeedLiner);

}  // namespace rerun::world
