// The ghost over a grave that breaks (smoosh_handler, pid_ghostFx): it flies before the cameras that saw the place, and only there. All of it is picture
#include <algorithm>

#include "world/behaviours.h"
#include "world/camera.h"
#include "world/picture.h"
#include "world/world.h"

namespace rerun::world {
namespace {

struct Shared : SharedFunc {
    using SharedFunc::SharedFunc;
};

struct Ghost : Func {
    using Func::Func;
    std::vector<Ref<Camera>> cameras;  // +18

    void runs(bool on) override {  // 0x5d850
        cameras.clear();
        if (!on) return;
        const Pack& own = *pack();
        for (const Ref<Camera>& camera : world.cameras)
            if (camera->sees(own.root().place().position, own.shared->seenWithin * 0.75f, world.cameraNearness())) cameras.push_back(camera);
    }

    void show(Picture& picture) const override {
        const pita::Pack& data = pack()->shared->data;
        if (cameras.empty() || !frame || data.meshes.empty() || data.meshes[0]->parts.empty() || data.meshes[0]->parts[0].textures.empty()) return;
        SeenGhost seen;
        seen.pack = pack()->id;
        for (size_t i = 0; i < pack()->frames.size(); i++)
            if (pack()->frames[i].get() == frame.get()) seen.frame = static_cast<uint16_t>(i);
        seen.path = data.meshes[0];
        seen.texture = &data.objects.at(data.meshes[0]->parts[0].textures[0]);
        for (size_t i = 0; i < world.cameras.size(); i++)
            if (std::ranges::find(cameras, world.cameras[i]) != cameras.end()) seen.cameras.push_back(static_cast<uint32_t>(i));
        seen.life = pack()->life;
        seen.before = std::min(1.0f, seen.life + pack()->shared->lifeRate * world.stepLength());
        picture.ghosts.push_back(std::move(seen));
    }

    void drop() override {
        cameras.clear();
        Func::drop();
    }
};

}  // namespace

RERUN_FUNC(dwGhostFx, Shared, Ghost);

}  // namespace rerun::world
