// Rain. The drops themselves go by the clock and stand nowhere (view/effects). In the step: every eighth of a second one
// splash somewhere before the camera, for which the original takes two of the game's random numbers while it draws
// (0x5b9f0); and the height of the ground there, at which the drops end.
#include <cmath>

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
    std::string splash;  // +34: a pack that nothing uses
    void load(Fields& f) override { f("pidSplash", splash); }
};

struct Rain : Func {
    using Func::Func;
    Ref<Object> texture;  // +14; most arenas have none, and no rain
    float splashed = 0;   // +28: when
    float age = 0;        // of the splash in the picture; a new one is drawn once with the age of the last

    // One for each player's camera: the original has rain on the ground only with one
    struct View {
        float ground = 0, level = 0;  // +1c, +20: the drops end at `level`, which follows by 1 m/s
        float drawn = 0;              // `level` of the picture, from before the step
        V3 splash;                    // +2c
        bool found = false;           // no ground: the original puts it 1024 m down
    };
    std::vector<View> views;
    uint32_t number = 0;

    void load(Fields& f) override {
        f("rainTexture", texture);
    }

    // 0x5b390, but for the drops
    void drawn() override {
        if (!texture) return;
        views.resize(world.cameras.size());
        age = static_cast<float>(static_cast<double>(world.time()) - splashed);
        if (world.setup.viewsOnScreen < 2 && age > 0.125f) {
            splashed = world.time();
            const float aside = static_cast<float>(world.random.next() * static_cast<double>(6.103702e-05f) - 1.0);
            const float ahead = static_cast<float>(world.random.next() * static_cast<double>(0.0006103702f));
            number++;
            for (size_t i = 0; i < views.size(); i++) {
                const Camera& camera = *world.cameras[i];
                // The axes of a place of the world: ahead, to the left, up
                const V3 forward = physics::axisX(camera.place.turn), left = physics::axisY(camera.place.turn);
                const double across = static_cast<double>(ahead) * aside;
                View& v = views[i];
                // Rounded where the original does
                v.splash = {left.x * across + camera.place.position.x + f32(forward.x * ahead).value(),
                            f32(f32(left.y * across) + camera.place.position.y) + f32(forward.y * ahead), camera.place.position.z};
                v.splash.x = camera.speed.x * 0.0625 + v.splash.x;
                v.splash.y = f32(camera.speed.y * 0.0625) + v.splash.y;
                physics::Ray ray{v.splash, -world.up(), 8};
                ray.meets = {false, false, false, true};
                physics::RayHit hit;
                v.found = world.space->ray(ray, hit);
                if (!v.found) continue;
                v.splash = hit.point;
                v.ground = static_cast<float>((v.splash.z - v.ground) * 0.5 + v.ground);
            }
        }
        for (View& v : views) {
            const float step = world.stepLength();
            v.drawn = v.level;
            if (v.ground < v.level) v.level = std::max(v.ground, v.level - step);
            else if (v.level < v.ground) v.level = std::min(v.ground, v.level + step);
        }
    }

    void show(Picture& picture) const override {
        const auto* drops = as<Resource>(texture.get());
        if (!drops) return;
        SeenRain& seen = picture.rain.emplace_back();
        seen.texture = &drops->data;
        for (const View& v : views) seen.views.push_back({v.drawn, v.found, v.splash, number, age});
    }
    void drop() override {
        texture = {};
        Func::drop();
    }
    void state(StateHash& h) const override {
        Func::state(h);
        h.add(splashed);
    }
};

}  // namespace

RERUN_FUNC(dwRain, Shared, Rain);

}  // namespace rerun::world
