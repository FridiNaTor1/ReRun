// Mist: four rings around each camera, that stay behind while it moves and fade into each other (view/effects draws them).
// Nothing of it leads back into the game.
#include <cmath>

#include "pita/pack.h"
#include "world/behaviours.h"
#include "world/fields.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::world {
namespace {

using physics::f32;

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
};

struct GroundFog : Func {
    using Func::Func;
    Ref<Object> texture;         // +14; most arenas have none, and no mist
    float bottom = 1, top = 13;  // +1c, +20: zMin and zMax of the file

    struct View {
        f32 bottom, top, ground;                        // +1c, +20, +24
        std::array<std::array<f32, 2>, 2> centres{};    // +28: where the rings of 38 and 44 m stay
        std::array<bool, 2> other{};                    // +38: which of its two speeds the fading one has
    };
    std::vector<View> views;

    void load(Fields& f) override {
        f("fogTexture", texture);
        f("zMin", bottom);
        f("zMax", top);
    }

    // The part of 0x5c470 that lasts from one picture to the next
    void drawn() override {
        if (!texture || world.setup.viewsOnScreen >= 2) return;
        while (views.size() < world.cameras.size()) {
            View& v = views.emplace_back();
            v.bottom = bottom, v.top = top;
        }
        for (size_t i = 0; i < views.size(); i++) {
            View& v = views[i];
            if (!(world.ticks() & 15)) {
                physics::Ray ray{world.cameras[i]->lookAt, -world.up(), 8};
                ray.meets = {false, false, false, true};
                physics::RayHit hit;
                if (world.space->ray(ray, hit)) v.ground = (hit.point.z - 3.0 - v.ground) * 0.125 + v.ground;
            }
            v.bottom = (v.ground - v.bottom) * world.stepLength() + v.bottom;
            v.top = v.bottom + 8.0;
            const physics::V3& eye = world.cameras[i]->place.position;
            if (!(eye.z < v.top + 32.0 && eye.z > v.bottom - 8.0)) continue;
            for (size_t k = 0; k < 2; k++) {
                const double x = eye.x - v.centres[k][0], y = eye.y - v.centres[k][1];
                if (std::sqrt(x * x + y * y) <= kRadius[k]) continue;
                v.centres[k] = {eye.x, eye.y};
                v.other[k] = !v.other[k];
            }
        }
    }

    void show(Picture& picture) const override {
        const auto* mist = as<Resource>(texture.get());
        if (!mist) return;
        SeenFog& seen = picture.fog.emplace_back();
        seen.texture = &mist->data;
        for (const View& v : views) {
            SeenFog::View& out = seen.views.emplace_back();
            out.bottom = v.bottom.value(), out.top = v.top.value(), out.ground = v.ground.value();
            for (size_t k = 0; k < 2; k++) out.centres[k] = {v.centres[k][0].value(), v.centres[k][1].value()}, out.other[k] = v.other[k];
        }
    }
    void drop() override {
        texture = {};
        Func::drop();
    }

    static constexpr std::array<double, 2> kRadius{38, 44};  // 0x27b2c4
};

}  // namespace

RERUN_FUNC(dwGroundFog, Shared, GroundFog);

}  // namespace rerun::world
