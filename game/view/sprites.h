#pragma once
// rtf_sprite (0x113300): Picture::sprites as triangles. Here is the kind that lies on the screen, whatever the camera does (+44 above 5, the
// function's last part): the writing and flashes over the films. The others, in the world, are Effects' (view/effects.h).
#include <string>
#include <unordered_map>

#include "data/disc.h"
#include "render/gpu.h"
#include "view/scene.h"
#include "world/picture.h"

namespace rerun::view {

class Sprites {
public:
    Sprites();
    ~Sprites();
    Sprites(const Sprites&) = delete;
    Sprites& operator=(const Sprites&) = delete;

    void use(const LevelData& data);

    // Over the finished picture of a view of this size, in the middle 4:3 of it: they were made for that. Signals go by the packs' and by `look`
    void onScreen(const world::Picture& picture, const Scene::Look& look, int width, int height);
    size_t missing() const { return missing_; }  // pictures

private:
    struct Texture {
        gpu::Handle picture = 0;
        pita::TextureLook look;
    };
    const Texture& texture(const pita::Object& sprite, const pita::Pack& pack);

    const LevelData* data_ = nullptr;
    std::unordered_map<const pita::Object*, Texture> textures_;  // by the l1_rtf_sprite
    gpu::Handle program_ = 0, pencil_ = 0;
    uint16_t layout_ = 0;
    size_t missing_ = 0;
};

}  // namespace rerun::view
